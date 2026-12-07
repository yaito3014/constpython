#ifndef YK_CONSTPYTHON_DETAIL_VALUE_HPP
#define YK_CONSTPYTHON_DETAIL_VALUE_HPP

#include <yk/constpython/detail/ast.hpp>
#include <yk/constpython/detail/names.hpp>

#include <cstdint>
#include <type_traits>
#include <utility>
#include <vector>

namespace yk::constpython::detail {

enum class type_tag : std::uint8_t {
  none,
  bool_,
  int_,
  str,        // ref: the contents, in the interpreter's string table
  list,       // heap: items
  tuple,      // heap: items
  dict,       // heap: items are keys, values are values, in insertion order
  set,        // heap: items, in insertion order
  range,      // heap: start, stop, step
  function,   // heap: function, closure, items are the defaults
  builtin,    // i: the name of a builtin function or exception class
  method,     // heap: items[0] is the receiver, function is the method's symbol
  exception,  // i: the class's name; heap: items are the args
  module,     // i: the module's name
  file,       // sys.stdin, the only file
};

// A Python object. Small immutable payloads live in the value itself; the rest live in the
// interpreter's tables, so that copies of the value alias the same object, as in Python. Being
// trivially copyable keeps copies cheap, which matters as constant evaluation counts every step.
struct value {
  type_tag tag = type_tag::none;
  std::int64_t i = 0;
  std::uint32_t ref = 0;  // str: the interpreter's string table; heap types: its heap

  [[nodiscard]] static constexpr value boolean(bool const b)
  {
    value v;
    v.tag = type_tag::bool_;
    v.i = b;
    return v;
  }

  [[nodiscard]] static constexpr value integer(std::int64_t const i)
  {
    value v;
    v.tag = type_tag::int_;
    v.i = i;
    return v;
  }

  [[nodiscard]] static constexpr value builtin(name const n)
  {
    value v;
    v.tag = type_tag::builtin;
    v.i = static_cast<std::int64_t>(n);
    return v;
  }

  [[nodiscard]] constexpr bool is_int() const noexcept { return tag == type_tag::int_ || tag == type_tag::bool_; }
  [[nodiscard]] constexpr name builtin_name() const noexcept { return static_cast<name>(i); }
};

static_assert(std::is_trivially_copyable_v<value>);

struct object {
  std::vector<value> items;
  std::vector<value> values;
  std::int64_t start = 0;
  std::int64_t stop = 0;
  std::int64_t step = 1;
  std::uint32_t function = 0;
  std::uint32_t closure = 0;
};

inline constexpr std::uint32_t no_function = static_cast<std::uint32_t>(-1);

// The variables of a module, function call, or comprehension
struct scope {
  std::vector<std::pair<symbol, value>> vars;
  std::uint32_t parent = 0;
  std::uint32_t function = no_function;  // the definition a function call runs
  bool captured = false;                 // by a closure, so it must outlive the call
};

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_VALUE_HPP
