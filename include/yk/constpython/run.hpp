#ifndef YK_CONSTPYTHON_RUN_HPP
#define YK_CONSTPYTHON_RUN_HPP

#include <yk/constpython/detail/ast.hpp>
#include <yk/constpython/detail/interpreter.hpp>
#include <yk/constpython/detail/parser.hpp>
#include <yk/constpython/detail/text.hpp>
#include <yk/constpython/error.hpp>
#include <yk/constpython/fixed_string.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace yk::constpython {

struct result {
  std::string output;  // what print wrote, including before an exception
  std::optional<error> exception;

  [[nodiscard]] constexpr bool ok() const noexcept { return !exception.has_value(); }
};

// Limits on a run; structural, so run can take them as a template argument
struct options {
  // Python's own default is 1000, but each Python call nests several C++ calls, and compilers
  // bound constant evaluation's call depth (512 by default in GCC and Clang): this default stays
  // under it, so deep recursion raises RecursionError instead of failing the evaluation
  int recursion_limit = 64;
  // the most output a compile-time run can produce
  std::size_t capacity = std::size_t{1} << 16;
};

// Runs a Python program, at compile time or at run time, with input as its stdin
[[nodiscard]] constexpr result exec(std::string_view const source, std::string_view const input, options const& opts = {})
{
  detail::program m;
  if (auto e = detail::parse(source, m)) return {{}, std::move(e)};
  detail::interpreter interp(m, input, opts.recursion_limit);
  auto e = interp.run();
  return {std::move(interp.output()), std::move(e)};
}

// Runs a Python program whose stdin is empty
[[nodiscard]] constexpr result exec(std::string_view const source, options const& opts = {}) { return exec(source, std::string_view(), opts); }

namespace detail {

// The output of a compile-time run, or its error, in storage that can outlive the evaluation
template<std::size_t Capacity>
struct run_buffer {
  bool ok = false;
  std::size_t length = 0;
  char chars[Capacity + 1]{};

  // for static_assert's message
  [[nodiscard]] constexpr std::size_t size() const noexcept { return length; }
  [[nodiscard]] constexpr char const* data() const noexcept { return chars; }
};

template<fixed_string Source, fixed_string Input, options Options, std::size_t Capacity = Options.capacity>
consteval run_buffer<Capacity> run_to_buffer()
{
  auto r = exec(Source.view(), Input.view(), Options);
  run_buffer<Capacity> b;
  b.ok = r.ok();
  std::string text = r.ok() ? std::move(r.output) : "constpython: " + r.exception->what();
  if (text.size() > Capacity && b.ok) {
    b.ok = false;
    text = "constpython: the output is longer than the capacity of " + to_decimal(static_cast<std::int64_t>(Capacity)) + " characters";
  }
  b.length = (std::min)(text.size(), Capacity);
  for (std::size_t i = 0; i != b.length; ++i) b.chars[i] = text[i];
  return b;
}

}  // namespace detail

// Runs a Python program at compile time with Input as its stdin, giving what it printed. An
// exception the program raises fails compilation, with the exception in the diagnostic when
// compiling as C++26.
template<fixed_string Source, fixed_string Input, options Options = options{}>
consteval auto run()
{
  constexpr auto buffer = detail::run_to_buffer<Source, Input, Options>();
#if __cpp_static_assert >= 202306L
#ifdef __clang__
  // Clang offers the message form in earlier modes too, as an extension it warns about
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wc++26-extensions"
#endif
  static_assert(buffer.ok, buffer);
#ifdef __clang__
#pragma clang diagnostic pop
#endif
#else
  static_assert(buffer.ok, "constpython: the program raised an exception; compile as C++26 to see it");
#endif
  fixed_string<buffer.length> out;
  for (std::size_t i = 0; i != buffer.length; ++i) out.chars[i] = buffer.chars[i];
  return out;
}

// Runs a Python program at compile time with an empty stdin
template<fixed_string Source, options Options = options{}>
consteval auto run()
{
  return run<Source, fixed_string<0>{}, Options>();
}

inline namespace literals {

template<fixed_string Source>
consteval auto operator""_py()
{
  return run<Source>();
}

}  // namespace literals

}  // namespace yk::constpython

#endif  // YK_CONSTPYTHON_RUN_HPP
