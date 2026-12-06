#ifndef YK_CONSTPYTHON_FIXED_STRING_HPP
#define YK_CONSTPYTHON_FIXED_STRING_HPP

#include <cstddef>
#include <string_view>

namespace yk::constpython {

// A string that can be a template argument, so a program's source and its output can be constants
template<std::size_t N>
struct fixed_string {
  // public so the type is structural
  char chars[N + 1]{};

  constexpr fixed_string() = default;

  // implicit, so a string literal can be the template argument
  constexpr fixed_string(char const (&s)[N + 1]) noexcept
  {
    for (std::size_t i = 0; i != N; ++i) chars[i] = s[i];
  }

  [[nodiscard]] static constexpr std::size_t size() noexcept { return N; }
  [[nodiscard]] constexpr char const* data() const noexcept { return chars; }
  [[nodiscard]] constexpr char const* c_str() const noexcept { return chars; }
  [[nodiscard]] constexpr std::string_view view() const noexcept { return {chars, N}; }

  constexpr operator std::string_view() const noexcept { return view(); }

  [[nodiscard]] friend constexpr bool operator==(fixed_string const& a, std::string_view const b) noexcept { return a.view() == b; }
};

template<std::size_t M>
fixed_string(char const (&)[M]) -> fixed_string<M - 1>;

}  // namespace yk::constpython

#endif  // YK_CONSTPYTHON_FIXED_STRING_HPP
