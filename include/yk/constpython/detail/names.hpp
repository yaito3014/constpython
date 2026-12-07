#ifndef YK_CONSTPYTHON_DETAIL_NAMES_HPP
#define YK_CONSTPYTHON_DETAIL_NAMES_HPP

#include <cstddef>
#include <cstdint>
#include <iterator>
#include <string_view>

namespace yk::constpython::detail {

// Names the interpreter knows. Every program interns them first, in this order, so a name's
// symbol is its enumerator and the interpreter can dispatch on symbols without comparing text.
enum class name : std::uint32_t {
  // builtin functions
  print,
  len,
  range,
  str,
  int_,
  bool_,
  list,
  tuple,
  dict,
  set,
  abs,
  min,
  max,
  sum,
  sorted,
  reversed,
  enumerate,
  zip,
  map,
  filter,
  any,
  all,
  repr,
  chr,
  ord,
  divmod,
  pow,
  hex,
  bin,
  oct,
  isinstance,
  format,
  input,
  // builtin exception classes
  BaseException,
  Exception,
  ArithmeticError,
  LookupError,
  ZeroDivisionError,
  OverflowError,
  IndexError,
  KeyError,
  ValueError,
  TypeError,
  NameError,
  UnboundLocalError,
  AttributeError,
  AssertionError,
  RuntimeError,
  RecursionError,
  NotImplementedError,
  EOFError,
  ImportError,
  ModuleNotFoundError,
  // keyword arguments and methods
  sep,
  end,
  key,
  reverse,
  start,
  append,
  pop,
  insert,
  extend,
  index,
  count,
  remove,
  clear,
  copy,
  sort,
  join,
  split,
  strip,
  lstrip,
  rstrip,
  upper,
  lower,
  replace,
  startswith,
  endswith,
  find,
  isdigit,
  isalpha,
  isspace,
  get,
  keys,
  values,
  items,
  setdefault,
  update,
  add,
  discard,
  union_,
  intersection,
  difference,
  symmetric_difference,
  intersection_update,
  difference_update,
  symmetric_difference_update,
  issubset,
  issuperset,
  isdisjoint,
  read,
  readline,
  readlines,
  // modules and their attributes
  sys,
  stdin_,
  count_,
};

inline constexpr name first_exception = name::BaseException;
inline constexpr name first_non_builtin = name::sep;

inline constexpr std::string_view name_spellings[] = {
    "print",
    "len",
    "range",
    "str",
    "int",
    "bool",
    "list",
    "tuple",
    "dict",
    "set",
    "abs",
    "min",
    "max",
    "sum",
    "sorted",
    "reversed",
    "enumerate",
    "zip",
    "map",
    "filter",
    "any",
    "all",
    "repr",
    "chr",
    "ord",
    "divmod",
    "pow",
    "hex",
    "bin",
    "oct",
    "isinstance",
    "format",
    "input",
    "BaseException",
    "Exception",
    "ArithmeticError",
    "LookupError",
    "ZeroDivisionError",
    "OverflowError",
    "IndexError",
    "KeyError",
    "ValueError",
    "TypeError",
    "NameError",
    "UnboundLocalError",
    "AttributeError",
    "AssertionError",
    "RuntimeError",
    "RecursionError",
    "NotImplementedError",
    "EOFError",
    "ImportError",
    "ModuleNotFoundError",
    "sep",
    "end",
    "key",
    "reverse",
    "start",
    "append",
    "pop",
    "insert",
    "extend",
    "index",
    "count",
    "remove",
    "clear",
    "copy",
    "sort",
    "join",
    "split",
    "strip",
    "lstrip",
    "rstrip",
    "upper",
    "lower",
    "replace",
    "startswith",
    "endswith",
    "find",
    "isdigit",
    "isalpha",
    "isspace",
    "get",
    "keys",
    "values",
    "items",
    "setdefault",
    "update",
    "add",
    "discard",
    "union",
    "intersection",
    "difference",
    "symmetric_difference",
    "intersection_update",
    "difference_update",
    "symmetric_difference_update",
    "issubset",
    "issuperset",
    "isdisjoint",
    "read",
    "readline",
    "readlines",
    "sys",
    "stdin",
};

static_assert(std::size(name_spellings) == static_cast<std::size_t>(name::count_));

[[nodiscard]] constexpr std::string_view spelling(name const n) noexcept { return name_spellings[static_cast<std::uint32_t>(n)]; }

[[nodiscard]] constexpr bool is_exception_class(name const n) noexcept { return first_exception <= n && n < first_non_builtin; }

// the direct base of a builtin exception class; BaseException is its own
[[nodiscard]] constexpr name exception_base(name const n) noexcept
{
  switch (n) {
    case name::ZeroDivisionError:
    case name::OverflowError:
      return name::ArithmeticError;
    case name::IndexError:
    case name::KeyError:
      return name::LookupError;
    case name::UnboundLocalError:
      return name::NameError;
    case name::ModuleNotFoundError:
      return name::ImportError;
    case name::RecursionError:
    case name::NotImplementedError:
      return name::RuntimeError;
    case name::Exception:
    case name::BaseException:
      return name::BaseException;
    default:
      return name::Exception;
  }
}

[[nodiscard]] constexpr bool is_subclass(name derived, name const base) noexcept
{
  while (true) {
    if (derived == base) return true;
    if (derived == name::BaseException) return false;
    derived = exception_base(derived);
  }
}

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_NAMES_HPP
