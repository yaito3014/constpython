#ifndef YK_CONSTPYTHON_DETAIL_AST_HPP
#define YK_CONSTPYTHON_DETAIL_AST_HPP

#include <yk/constpython/detail/names.hpp>

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace yk::constpython::detail {

// Nodes refer to each other by index into the program's tables, which keeps the tree in a few
// vectors instead of a web of separate allocations.
using node_id = std::uint32_t;
using symbol = std::uint32_t;

inline constexpr node_id no_node = static_cast<node_id>(-1);
inline constexpr symbol no_symbol = static_cast<symbol>(-1);

[[nodiscard]] constexpr symbol symbol_of(name const n) noexcept { return static_cast<symbol>(n); }

enum class binary_op : std::uint8_t { add, sub, mul, truediv, floordiv, mod, pow, lshift, rshift, bitand_, bitor_, bitxor, matmul };
enum class unary_op : std::uint8_t { neg, pos, invert };
enum class compare_op : std::uint8_t { eq, ne, lt, le, gt, ge, in, not_in, is, is_not };

enum class expr_kind : std::uint8_t {
  name,      // sym
  integer,   // integer
  floating,  // text
  string,    // text
  none,
  true_,
  false_,
  fstring,      // items: string and formatted parts
  formatted,    // a: value, b: format spec (fstring) or no_node, conversion
  list,         // items
  tuple,        // items
  dict,         // items: keys, items2: values
  set,          // items
  starred,      // a
  unary,        // unary, a
  binary,       // binary, a, b
  compare,      // items: operands, compares
  and_,         // items
  or_,          // items
  not_,         // a
  conditional,  // a if b else c
  call,         // a: callee, items: positional, keywords and items2: keyword arguments
  attribute,    // a, sym
  subscript,    // a[b]
  slice,        // a:b:c, each may be no_node
  lambda,       // function
  list_comp,    // a: element, comprehension
  set_comp,     // a: element, comprehension
  dict_comp,    // a: key, b: value, comprehension
};

struct expr {
  expr_kind kind = expr_kind::none;
  int line = 0;
  node_id a = no_node;
  node_id b = no_node;
  node_id c = no_node;
  std::vector<node_id> items;
  std::vector<node_id> items2;
  std::vector<compare_op> compares;
  std::vector<symbol> keywords;
  symbol sym = no_symbol;
  binary_op binary = binary_op::add;
  unary_op unary = unary_op::neg;
  char conversion = 0;  // 'r' or 's' for a formatted value with !r or !s
  std::uint32_t function = 0;
  std::uint32_t comprehension = 0;
  std::int64_t integer = 0;
  std::string text;
};

// One "for target in iter if cond..." clause; the clauses of a comprehension are chained by next
struct comprehension {
  node_id target = no_node;
  node_id iter = no_node;
  std::vector<node_id> conditions;
  std::uint32_t next = static_cast<std::uint32_t>(-1);
};

enum class stmt_kind : std::uint8_t {
  expr,        // a
  assign,      // targets = a
  aug_assign,  // targets[0] binary= a
  if_,         // if a: body else: orelse
  while_,      // while a: body else: orelse
  for_,        // for targets[0] in a: body else: orelse
  break_,
  continue_,
  pass,
  return_,  // a or no_node
  def,      // function
  global,
  nonlocal,
  assert_,      // a, b: message or no_node
  del,          // targets
  raise,        // a or no_node
  try_,         // body, handlers, orelse, finalbody
  import_,      // aliases
  import_from,  // from, aliases; relative when it has leading dots
};

// "a.b.c as x" in an import, or "c as x" in a from-import, where path is just c
struct import_alias {
  std::vector<symbol> path;
  symbol as = no_symbol;
};

struct stmt {
  stmt_kind kind = stmt_kind::pass;
  int line = 0;
  node_id a = no_node;
  node_id b = no_node;
  binary_op binary = binary_op::add;
  std::uint32_t function = 0;
  std::vector<node_id> targets;
  std::vector<node_id> body;
  std::vector<node_id> orelse;
  std::vector<node_id> finalbody;
  std::vector<std::uint32_t> handlers;
  std::vector<import_alias> aliases;  // empty for "from m import *"
  std::vector<symbol> from;
  bool relative = false;
};

struct handler {
  node_id type = no_node;  // no_node for a bare except
  symbol as = no_symbol;
  std::vector<node_id> body;
};

struct parameter {
  symbol sym = no_symbol;
  node_id default_value = no_node;
};

struct function_def {
  symbol sym = no_symbol;
  std::vector<parameter> params;
  std::vector<parameter> kwonly;
  symbol vararg = no_symbol;
  symbol kwarg = no_symbol;
  std::vector<node_id> body;
  // determined from the body as Python does: a name assigned anywhere in it is local, unless declared otherwise
  std::vector<symbol> locals;
  std::vector<symbol> globals;
  std::vector<symbol> nonlocals;
};

[[nodiscard]] constexpr bool contains(std::vector<symbol> const& v, symbol const s) noexcept
{
  for (symbol const x : v) {
    if (x == s) return true;
  }
  return false;
}

struct program {
  std::vector<expr> exprs;
  std::vector<stmt> stmts;
  std::vector<function_def> functions;
  std::vector<comprehension> comprehensions;
  std::vector<handler> handlers;
  std::vector<std::string_view> symbols;
  std::vector<node_id> body;

  constexpr program()
  {
    for (auto const s : name_spellings) symbols.push_back(s);
  }

  [[nodiscard]] constexpr symbol intern(std::string_view const s)
  {
    for (std::size_t i = 0; i != symbols.size(); ++i) {
      if (symbols[i] == s) return static_cast<symbol>(i);
    }
    symbols.push_back(s);
    return static_cast<symbol>(symbols.size() - 1);
  }
};

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_AST_HPP
