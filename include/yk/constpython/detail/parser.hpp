#ifndef YK_CONSTPYTHON_DETAIL_PARSER_HPP
#define YK_CONSTPYTHON_DETAIL_PARSER_HPP

#include <yk/constpython/detail/ast.hpp>
#include <yk/constpython/detail/checked.hpp>
#include <yk/constpython/detail/lexer.hpp>
#include <yk/constpython/detail/text.hpp>
#include <yk/constpython/error.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yk::constpython::detail {

// A recursive-descent parser over the token stream. After the first error every lookahead sees
// the end token, so the descent unwinds without each rule checking for failure.
class parser {
public:
  constexpr parser(std::vector<token> toks, program& m) : toks_(std::move(toks)), m_(m) {}

  [[nodiscard]] constexpr std::optional<error> parse_module()
  {
    while (!failed() && peek().kind != token_kind::end) {
      if (accept(token_kind::newline)) continue;
      statement(m_.body);
    }
    return err_;
  }

private:
  // a function body's names, or a comprehension's, whose targets are local to it
  struct scope_context {
    bool function = false;
    std::vector<symbol> assigned;
    std::vector<symbol> globals;
    std::vector<symbol> nonlocals;
  };

  std::vector<token> toks_;
  std::size_t pos_ = 0;
  program& m_;
  std::optional<error> err_;
  std::vector<scope_context> scopes_;
  int loops_ = 0;  // enclosing loops in the current function, for break and continue

  // --- tokens ---

  [[nodiscard]] constexpr bool failed() const noexcept { return err_.has_value(); }

  [[nodiscard]] constexpr token const& peek(std::size_t const k = 0) const
  {
    if (failed()) return toks_.back();
    return toks_[(std::min)(pos_ + k, toks_.size() - 1)];
  }

  constexpr token const& advance()
  {
    token const& t = peek();
    if (!failed() && pos_ + 1 < toks_.size()) ++pos_;
    return t;
  }

  constexpr void fail(std::string message, char const* type = "SyntaxError")
  {
    if (!err_) err_ = error{type, std::move(message), toks_[pos_].line};
  }

  [[nodiscard]] constexpr bool check(token_kind const k) const { return peek().kind == k; }

  [[nodiscard]] constexpr bool is_op(std::string_view const op, std::size_t const k = 0) const { return peek(k).kind == token_kind::op && peek(k).text == op; }

  [[nodiscard]] constexpr bool is_keyword(std::string_view const kw) const { return peek().kind == token_kind::name && peek().text == kw; }

  constexpr bool accept(token_kind const k)
  {
    if (!check(k)) return false;
    advance();
    return true;
  }

  constexpr bool accept_op(std::string_view const op)
  {
    if (!is_op(op)) return false;
    advance();
    return true;
  }

  constexpr bool accept_keyword(std::string_view const kw)
  {
    if (!is_keyword(kw)) return false;
    advance();
    return true;
  }

  constexpr void expect_op(std::string_view const op)
  {
    if (!accept_op(op)) fail("expected '" + std::string(op) + "'");
  }

  constexpr void expect_keyword(std::string_view const kw)
  {
    if (!accept_keyword(kw)) fail("expected '" + std::string(kw) + "'");
  }

  [[nodiscard]] constexpr symbol expect_name()
  {
    token const& t = peek();
    if (t.kind != token_kind::name || detail::is_keyword(t.text)) {
      fail("invalid syntax");
      return no_symbol;
    }
    advance();
    return m_.intern(t.text);
  }

  [[nodiscard]] constexpr bool starts_expression() const
  {
    token const& t = peek();
    switch (t.kind) {
      case token_kind::name:
        return !detail::is_keyword(t.text) || t.text == "None" || t.text == "True" || t.text == "False" || t.text == "not" || t.text == "lambda";
      case token_kind::number:
      case token_kind::string:
      case token_kind::fstring:
        return true;
      case token_kind::op:
        return t.text == "(" || t.text == "[" || t.text == "{" || t.text == "-" || t.text == "+" || t.text == "~" || t.text == "*";
      default:
        return false;
    }
  }

  // --- scopes ---

  constexpr void push_scope(bool const function)
  {
    scope_context ctx;
    ctx.function = function;
    scopes_.push_back(std::move(ctx));
  }

  constexpr void record_assign(symbol const s)
  {
    if (scopes_.empty() || !scopes_.back().function) return;
    if (!contains(scopes_.back().assigned, s)) scopes_.back().assigned.push_back(s);
  }

  constexpr void finish_function(function_def& f)
  {
    scope_context ctx = std::move(scopes_.back());
    scopes_.pop_back();
    auto const add_local = [&](symbol const s) {
      if (s != no_symbol && !contains(ctx.globals, s) && !contains(ctx.nonlocals, s) && !contains(f.locals, s)) f.locals.push_back(s);
    };
    for (auto const& p : f.params) add_local(p.sym);
    for (auto const& p : f.kwonly) add_local(p.sym);
    add_local(f.vararg);
    add_local(f.kwarg);
    for (symbol const s : ctx.assigned) add_local(s);
    f.globals = std::move(ctx.globals);
    f.nonlocals = std::move(ctx.nonlocals);
  }

  // --- nodes ---

  constexpr node_id add(expr e)
  {
    m_.exprs.push_back(std::move(e));
    return static_cast<node_id>(m_.exprs.size() - 1);
  }

  constexpr node_id add(stmt s)
  {
    m_.stmts.push_back(std::move(s));
    return static_cast<node_id>(m_.stmts.size() - 1);
  }

  [[nodiscard]] constexpr expr make(expr_kind const kind, int const line) const
  {
    expr e;
    e.kind = kind;
    e.line = line;
    return e;
  }

  [[nodiscard]] constexpr stmt make_stmt(stmt_kind const kind, int const line) const
  {
    stmt s;
    s.kind = kind;
    s.line = line;
    return s;
  }

  // Checks that an expression can be assigned to, recording the names it binds
  constexpr void check_target(node_id const id)
  {
    if (failed()) return;
    switch (m_.exprs[id].kind) {
      case expr_kind::name:
        record_assign(m_.exprs[id].sym);
        return;
      case expr_kind::tuple:
      case expr_kind::list: {
        auto const items = m_.exprs[id].items;
        for (node_id const item : items) check_target(item);
        return;
      }
      case expr_kind::starred:
        check_target(m_.exprs[id].a);
        return;
      case expr_kind::subscript:
      case expr_kind::attribute:
        return;
      case expr_kind::integer:
      case expr_kind::floating:
      case expr_kind::string:
      case expr_kind::fstring:
      case expr_kind::none:
      case expr_kind::true_:
      case expr_kind::false_:
        fail("cannot assign to literal");
        return;
      default:
        fail("cannot assign to expression");
        return;
    }
  }

  // --- statements ---

  constexpr void statement(std::vector<node_id>& out)
  {
    token const& t = peek();
    if (t.kind == token_kind::indent) return fail("unexpected indent", "IndentationError");
    if (t.kind == token_kind::name) {
      if (t.text == "if") return out.push_back(if_statement());
      if (t.text == "while") return out.push_back(while_statement());
      if (t.text == "for") return out.push_back(for_statement());
      if (t.text == "def") return out.push_back(def_statement());
      if (t.text == "try") return out.push_back(try_statement());
      if (t.text == "class" || t.text == "with" || t.text == "async" || t.text == "yield" || t.text == "await") {
        return fail("'" + std::string(t.text) + "' is not supported by constpython");
      }
    }
    simple_statements(out);
  }

  constexpr std::vector<node_id> block()
  {
    std::vector<node_id> body;
    expect_op(":");
    if (accept(token_kind::newline)) {
      if (!accept(token_kind::indent)) {
        fail("expected an indented block", "IndentationError");
        return body;
      }
      while (!failed() && !check(token_kind::dedent) && !check(token_kind::end)) statement(body);
      accept(token_kind::dedent);
    } else {
      simple_statements(body);
    }
    return body;
  }

  constexpr void simple_statements(std::vector<node_id>& out)
  {
    while (!failed()) {
      out.push_back(small_statement());
      if (!accept_op(";") || check(token_kind::newline) || check(token_kind::end)) break;
    }
    if (!accept(token_kind::newline) && !check(token_kind::end)) fail("invalid syntax");
  }

  constexpr node_id small_statement()
  {
    int const line = peek().line;
    if (accept_keyword("pass")) return add(make_stmt(stmt_kind::pass, line));
    if (is_keyword("break") || is_keyword("continue")) {
      bool const is_break = peek().text == "break";
      if (loops_ == 0) fail(is_break ? "'break' outside loop" : "'continue' not properly in loop");
      advance();
      return add(make_stmt(is_break ? stmt_kind::break_ : stmt_kind::continue_, line));
    }
    if (is_keyword("return")) {
      if (scopes_.empty() || !scopes_.back().function) fail("'return' outside function");
      advance();
      stmt s = make_stmt(stmt_kind::return_, line);
      if (starts_expression()) s.a = testlist();
      return add(std::move(s));
    }
    if (is_keyword("global") || is_keyword("nonlocal")) {
      bool const global = peek().text == "global";
      advance();
      if (!global && (scopes_.empty() || !scopes_.back().function)) fail("nonlocal declaration not allowed at module level");
      do {
        symbol const s = expect_name();
        if (!scopes_.empty() && scopes_.back().function) (global ? scopes_.back().globals : scopes_.back().nonlocals).push_back(s);
      } while (accept_op(","));
      return add(make_stmt(global ? stmt_kind::global : stmt_kind::nonlocal, line));
    }
    if (accept_keyword("assert")) {
      stmt s = make_stmt(stmt_kind::assert_, line);
      s.a = test();
      if (accept_op(",")) s.b = test();
      return add(std::move(s));
    }
    if (accept_keyword("del")) {
      stmt s = make_stmt(stmt_kind::del, line);
      do {
        node_id const target = bitwise_or();
        check_target(target);
        s.targets.push_back(target);
      } while (accept_op(",") && starts_expression());
      return add(std::move(s));
    }
    if (accept_keyword("import")) {
      stmt s = make_stmt(stmt_kind::import_, line);
      do {
        import_alias alias;
        alias.path = dotted_name();
        if (accept_keyword("as")) alias.as = expect_name();
        record_assign(alias.as != no_symbol ? alias.as : alias.path.front());
        s.aliases.push_back(std::move(alias));
      } while (accept_op(","));
      return add(std::move(s));
    }
    if (accept_keyword("from")) return import_from(line);
    if (accept_keyword("raise")) {
      stmt s = make_stmt(stmt_kind::raise, line);
      if (starts_expression()) {
        s.a = test();
        if (accept_keyword("from")) static_cast<void>(test());
      }
      return add(std::move(s));
    }

    node_id const first = testlist();
    if (is_op("=")) {
      stmt s = make_stmt(stmt_kind::assign, line);
      s.targets.push_back(first);
      while (accept_op("=")) s.targets.push_back(testlist());
      s.a = s.targets.back();
      s.targets.pop_back();
      for (node_id const t : s.targets) check_target(t);
      return add(std::move(s));
    }
    if (is_op(":")) {
      // an annotated assignment, whose annotation is parsed and discarded
      advance();
      check_target(first);
      static_cast<void>(test());
      if (!accept_op("=")) return add(make_stmt(stmt_kind::pass, line));
      stmt s = make_stmt(stmt_kind::assign, line);
      s.targets.push_back(first);
      s.a = testlist();
      return add(std::move(s));
    }
    constexpr std::pair<std::string_view, binary_op> aug_ops[] = {
        {"+=", binary_op::add},    {"-=", binary_op::sub},    {"*=", binary_op::mul},     {"/=", binary_op::truediv}, {"//=", binary_op::floordiv},
        {"%=", binary_op::mod},    {"**=", binary_op::pow},   {"<<=", binary_op::lshift}, {">>=", binary_op::rshift}, {"&=", binary_op::bitand_},
        {"|=", binary_op::bitor_}, {"^=", binary_op::bitxor}, {"@=", binary_op::matmul},
    };
    for (auto const& [spelling, op] : aug_ops) {
      if (!is_op(spelling)) continue;
      advance();
      auto const kind = m_.exprs[first].kind;
      if (kind != expr_kind::name && kind != expr_kind::subscript && kind != expr_kind::attribute) {
        fail("illegal expression for augmented assignment");
      }
      check_target(first);
      stmt s = make_stmt(stmt_kind::aug_assign, line);
      s.targets.push_back(first);
      s.binary = op;
      s.a = testlist();
      return add(std::move(s));
    }
    stmt s = make_stmt(stmt_kind::expr, line);
    s.a = first;
    return add(std::move(s));
  }

  constexpr std::vector<symbol> dotted_name()
  {
    std::vector<symbol> path{expect_name()};
    while (accept_op(".")) path.push_back(expect_name());
    return path;
  }

  constexpr node_id import_from(int const line)
  {
    stmt s = make_stmt(stmt_kind::import_from, line);
    while (is_op(".") || is_op("...")) {
      s.relative = true;
      advance();
    }
    if (!s.relative || !is_keyword("import")) s.from = dotted_name();
    expect_keyword("import");
    if (accept_op("*")) {
      if (!scopes_.empty() && scopes_.back().function) fail("import * only allowed at module level");
      return add(std::move(s));
    }
    bool const parenthesized = accept_op("(");
    do {
      if (parenthesized && is_op(")") && !s.aliases.empty()) break;
      import_alias alias;
      alias.path.push_back(expect_name());
      if (accept_keyword("as")) alias.as = expect_name();
      record_assign(alias.as != no_symbol ? alias.as : alias.path.front());
      s.aliases.push_back(std::move(alias));
      if (!parenthesized && is_op(",") && (peek(1).kind == token_kind::newline || peek(1).kind == token_kind::end)) {
        fail("trailing comma not allowed without surrounding parentheses");
      }
    } while (!failed() && accept_op(","));
    if (parenthesized) expect_op(")");
    return add(std::move(s));
  }

  constexpr node_id if_statement()
  {
    stmt s = make_stmt(stmt_kind::if_, peek().line);
    advance();  // if or elif
    s.a = test();
    s.body = block();
    if (is_keyword("elif")) {
      s.orelse.push_back(if_statement());
    } else if (accept_keyword("else")) {
      s.orelse = block();
    }
    return add(std::move(s));
  }

  constexpr std::vector<node_id> loop_body()
  {
    ++loops_;
    auto body = block();
    --loops_;
    return body;
  }

  constexpr node_id while_statement()
  {
    stmt s = make_stmt(stmt_kind::while_, peek().line);
    advance();
    s.a = test();
    s.body = loop_body();
    if (accept_keyword("else")) s.orelse = block();
    return add(std::move(s));
  }

  constexpr node_id for_statement()
  {
    stmt s = make_stmt(stmt_kind::for_, peek().line);
    advance();
    node_id const target = target_list();
    check_target(target);
    s.targets.push_back(target);
    expect_keyword("in");
    s.a = testlist();
    s.body = loop_body();
    if (accept_keyword("else")) s.orelse = block();
    return add(std::move(s));
  }

  constexpr node_id try_statement()
  {
    stmt s = make_stmt(stmt_kind::try_, peek().line);
    advance();
    s.body = block();
    while (accept_keyword("except")) {
      handler h;
      if (!is_op(":")) {
        h.type = test();
        if (accept_keyword("as")) {
          h.as = expect_name();
          record_assign(h.as);
        }
      }
      h.body = block();
      m_.handlers.push_back(std::move(h));
      s.handlers.push_back(static_cast<std::uint32_t>(m_.handlers.size() - 1));
    }
    if (accept_keyword("else")) s.orelse = block();
    if (accept_keyword("finally")) s.finalbody = block();
    if (s.handlers.empty() && s.finalbody.empty()) fail("expected 'except' or 'finally' block");
    return add(std::move(s));
  }

  constexpr void parameters(function_def& f, std::string_view const close, bool const annotations)
  {
    bool kwonly = false;
    bool seen_default = false;
    while (!failed() && !is_op(close)) {
      if (accept_op("**")) {
        f.kwarg = expect_name();
        if (annotations && accept_op(":")) static_cast<void>(test());
      } else if (accept_op("*")) {
        kwonly = true;
        if (!is_op(",") && !is_op(close)) {
          f.vararg = expect_name();
          if (annotations && accept_op(":")) static_cast<void>(test());
        }
      } else if (!accept_op("/")) {
        parameter p{expect_name()};
        if (annotations && accept_op(":")) static_cast<void>(test());
        if (accept_op("=")) {
          p.default_value = test();
          seen_default = true;
        } else if (seen_default && !kwonly) {
          fail("parameter without a default follows parameter with a default");
        }
        (kwonly ? f.kwonly : f.params).push_back(p);
      }
      if (!accept_op(",")) break;
    }
  }

  constexpr node_id def_statement()
  {
    stmt s = make_stmt(stmt_kind::def, peek().line);
    advance();
    function_def f;
    f.sym = expect_name();
    record_assign(f.sym);
    push_scope(true);
    expect_op("(");
    parameters(f, ")", true);
    expect_op(")");
    if (accept_op("->")) static_cast<void>(test());
    int const outer_loops = std::exchange(loops_, 0);
    f.body = block();
    loops_ = outer_loops;
    finish_function(f);
    m_.functions.push_back(std::move(f));
    s.function = static_cast<std::uint32_t>(m_.functions.size() - 1);
    return add(std::move(s));
  }

  // --- expressions ---

  // a comma-separated list of expressions, which is a tuple if it has a comma
  constexpr node_id testlist()
  {
    int const line = peek().line;
    node_id const first = test_or_star();
    if (!is_op(",")) return first;
    expr e = make(expr_kind::tuple, line);
    e.items.push_back(first);
    while (accept_op(",") && starts_expression()) e.items.push_back(test_or_star());
    return add(std::move(e));
  }

  // the targets of a for loop or comprehension, which stop before "in"
  constexpr node_id target_list()
  {
    int const line = peek().line;
    auto const item = [&] {
      if (!is_op("*")) return bitwise_or();
      expr e = make(expr_kind::starred, peek().line);
      advance();
      e.a = bitwise_or();
      return add(std::move(e));
    };
    node_id const first = item();
    if (!is_op(",")) return first;
    expr e = make(expr_kind::tuple, line);
    e.items.push_back(first);
    while (accept_op(",") && !is_keyword("in")) e.items.push_back(item());
    return add(std::move(e));
  }

  constexpr node_id test_or_star()
  {
    if (!is_op("*")) return test();
    expr e = make(expr_kind::starred, peek().line);
    advance();
    e.a = bitwise_or();
    return add(std::move(e));
  }

  constexpr node_id test()
  {
    if (is_keyword("lambda")) return lambda();
    int const line = peek().line;
    node_id const body = or_test();
    if (!accept_keyword("if")) return body;
    expr e = make(expr_kind::conditional, line);
    e.a = body;
    e.b = or_test();
    expect_keyword("else");
    e.c = test();
    return add(std::move(e));
  }

  constexpr node_id lambda()
  {
    int const line = peek().line;
    advance();
    function_def f;
    f.sym = m_.intern("<lambda>");
    push_scope(true);
    parameters(f, ":", false);
    expect_op(":");
    stmt ret = make_stmt(stmt_kind::return_, line);
    ret.a = test();
    f.body.push_back(add(std::move(ret)));
    finish_function(f);
    m_.functions.push_back(std::move(f));
    expr e = make(expr_kind::lambda, line);
    e.function = static_cast<std::uint32_t>(m_.functions.size() - 1);
    return add(std::move(e));
  }

  constexpr node_id or_test() { return boolean_chain(expr_kind::or_, "or", &parser::and_test); }

  constexpr node_id and_test() { return boolean_chain(expr_kind::and_, "and", &parser::not_test); }

  constexpr node_id boolean_chain(expr_kind const kind, std::string_view const keyword, node_id (parser::*operand)())
  {
    int const line = peek().line;
    node_id const first = (this->*operand)();
    if (!is_keyword(keyword)) return first;
    expr e = make(kind, line);
    e.items.push_back(first);
    while (accept_keyword(keyword)) e.items.push_back((this->*operand)());
    return add(std::move(e));
  }

  constexpr node_id not_test()
  {
    if (!is_keyword("not")) return comparison();
    expr e = make(expr_kind::not_, peek().line);
    advance();
    e.a = not_test();
    return add(std::move(e));
  }

  constexpr std::optional<compare_op> accept_compare_op()
  {
    constexpr std::pair<std::string_view, compare_op> ops[] = {
        {"==", compare_op::eq}, {"!=", compare_op::ne}, {"<", compare_op::lt}, {"<=", compare_op::le}, {">", compare_op::gt}, {">=", compare_op::ge},
    };
    for (auto const& [spelling, op] : ops) {
      if (accept_op(spelling)) return op;
    }
    if (accept_keyword("in")) return compare_op::in;
    if (is_keyword("not") && peek(1).kind == token_kind::name && peek(1).text == "in") {
      advance();
      advance();
      return compare_op::not_in;
    }
    if (accept_keyword("is")) return accept_keyword("not") ? compare_op::is_not : compare_op::is;
    return std::nullopt;
  }

  constexpr node_id comparison()
  {
    int const line = peek().line;
    node_id const first = bitwise_or();
    auto op = accept_compare_op();
    if (!op) return first;
    expr e = make(expr_kind::compare, line);
    e.items.push_back(first);
    while (op) {
      e.compares.push_back(*op);
      e.items.push_back(bitwise_or());
      op = accept_compare_op();
    }
    return add(std::move(e));
  }

  struct binary_level {
    std::string_view spelling;
    binary_op op;
  };

  constexpr node_id binary_chain(std::initializer_list<binary_level> const levels, node_id (parser::*operand)())
  {
    node_id left = (this->*operand)();
    while (true) {
      bool matched = false;
      for (auto const& level : levels) {
        if (!is_op(level.spelling)) continue;
        expr e = make(expr_kind::binary, peek().line);
        advance();
        e.binary = level.op;
        e.a = left;
        e.b = (this->*operand)();
        left = add(std::move(e));
        matched = true;
        break;
      }
      if (!matched) return left;
    }
  }

  constexpr node_id bitwise_or() { return binary_chain({{"|", binary_op::bitor_}}, &parser::bitwise_xor); }
  constexpr node_id bitwise_xor() { return binary_chain({{"^", binary_op::bitxor}}, &parser::bitwise_and); }
  constexpr node_id bitwise_and() { return binary_chain({{"&", binary_op::bitand_}}, &parser::shift); }
  constexpr node_id shift() { return binary_chain({{"<<", binary_op::lshift}, {">>", binary_op::rshift}}, &parser::arith); }
  constexpr node_id arith() { return binary_chain({{"+", binary_op::add}, {"-", binary_op::sub}}, &parser::term); }

  constexpr node_id term()
  {
    return binary_chain(
        {{"*", binary_op::mul}, {"/", binary_op::truediv}, {"//", binary_op::floordiv}, {"%", binary_op::mod}, {"@", binary_op::matmul}}, &parser::factor
    );
  }

  constexpr node_id factor()
  {
    constexpr std::pair<std::string_view, unary_op> ops[] = {{"-", unary_op::neg}, {"+", unary_op::pos}, {"~", unary_op::invert}};
    for (auto const& [spelling, op] : ops) {
      if (!is_op(spelling)) continue;
      expr e = make(expr_kind::unary, peek().line);
      advance();
      e.unary = op;
      e.a = factor();
      return add(std::move(e));
    }
    return power();
  }

  constexpr node_id power()
  {
    node_id const base = primary();
    if (!is_op("**")) return base;
    expr e = make(expr_kind::binary, peek().line);
    advance();
    e.binary = binary_op::pow;
    e.a = base;
    e.b = factor();
    return add(std::move(e));
  }

  constexpr node_id primary()
  {
    node_id value = atom();
    while (!failed()) {
      int const line = peek().line;
      if (accept_op("(")) {
        value = call(value, line);
      } else if (accept_op("[")) {
        expr e = make(expr_kind::subscript, line);
        e.a = value;
        e.b = subscript_index();
        expect_op("]");
        value = add(std::move(e));
      } else if (accept_op(".")) {
        expr e = make(expr_kind::attribute, line);
        e.a = value;
        e.sym = expect_name();
        value = add(std::move(e));
      } else {
        break;
      }
    }
    return value;
  }

  constexpr node_id call(node_id const callee, int const line)
  {
    expr e = make(expr_kind::call, line);
    e.a = callee;
    while (!failed() && !is_op(")")) {
      if (is_op("*")) {
        e.items.push_back(test_or_star());
      } else if (is_op("**")) {
        fail("'**' argument unpacking is not supported by constpython");
      } else if (peek().kind == token_kind::name && is_op("=", 1)) {
        e.keywords.push_back(expect_name());
        advance();
        e.items2.push_back(test());
      } else {
        int const arg_line = peek().line;
        node_id arg = test();
        // a generator expression as the sole argument needs no parentheses of its own
        if (is_keyword("for")) arg = comprehension_tail(expr_kind::list_comp, arg, no_node, arg_line);
        e.items.push_back(arg);
      }
      if (!accept_op(",")) break;
    }
    expect_op(")");
    return add(std::move(e));
  }

  constexpr node_id subscript_item()
  {
    int const line = peek().line;
    node_id const lower = is_op(":") ? no_node : test();
    if (!accept_op(":")) return lower;
    expr e = make(expr_kind::slice, line);
    e.a = lower;
    auto const at_bound_end = [&] { return is_op(":") || is_op("]") || is_op(","); };
    if (!at_bound_end()) e.b = test();
    if (accept_op(":") && !at_bound_end()) e.c = test();
    return add(std::move(e));
  }

  constexpr node_id subscript_index()
  {
    int const line = peek().line;
    node_id const first = subscript_item();
    if (!is_op(",")) return first;
    expr e = make(expr_kind::tuple, line);
    e.items.push_back(first);
    while (accept_op(",") && !is_op("]")) e.items.push_back(subscript_item());
    return add(std::move(e));
  }

  // the "for ... in ... if ..." clauses after a comprehension's element
  constexpr node_id comprehension_tail(expr_kind const kind, node_id const element, node_id const value, int const line)
  {
    push_scope(false);
    expr e = make(kind, line);
    e.a = element;
    e.b = value;
    std::uint32_t previous = static_cast<std::uint32_t>(-1);
    while (!failed() && accept_keyword("for")) {
      comprehension c;
      c.target = target_list();
      check_target(c.target);
      expect_keyword("in");
      c.iter = or_test();
      while (accept_keyword("if")) c.conditions.push_back(or_test());
      m_.comprehensions.push_back(std::move(c));
      auto const index = static_cast<std::uint32_t>(m_.comprehensions.size() - 1);
      if (previous == static_cast<std::uint32_t>(-1)) {
        e.comprehension = index;
      } else {
        m_.comprehensions[previous].next = index;
      }
      previous = index;
    }
    scopes_.pop_back();
    return add(std::move(e));
  }

  // the items after the first of a bracketed display, up to the closing bracket
  constexpr void display_items(expr& e, std::string_view const close)
  {
    while (accept_op(",") && !is_op(close)) e.items.push_back(test_or_star());
    expect_op(close);
  }

  constexpr node_id atom()
  {
    token const& t = peek();
    int const line = t.line;
    switch (t.kind) {
      case token_kind::name: {
        if (accept_keyword("None")) return add(make(expr_kind::none, line));
        if (accept_keyword("True")) return add(make(expr_kind::true_, line));
        if (accept_keyword("False")) return add(make(expr_kind::false_, line));
        expr e = make(expr_kind::name, line);
        e.sym = expect_name();
        return add(std::move(e));
      }
      case token_kind::number:
        return number();
      case token_kind::string:
      case token_kind::fstring:
        return strings();
      case token_kind::op:
        break;
      default:
        fail("invalid syntax");
        return no_node;
    }

    if (accept_op("(")) {
      if (accept_op(")")) return add(make(expr_kind::tuple, line));
      node_id const first = test_or_star();
      if (is_keyword("for")) {
        node_id const comp = comprehension_tail(expr_kind::list_comp, first, no_node, line);
        expect_op(")");
        return comp;
      }
      if (!is_op(",")) {
        expect_op(")");
        return first;
      }
      expr e = make(expr_kind::tuple, line);
      e.items.push_back(first);
      display_items(e, ")");
      return add(std::move(e));
    }
    if (accept_op("[")) {
      expr e = make(expr_kind::list, line);
      if (accept_op("]")) return add(std::move(e));
      node_id const first = test_or_star();
      if (is_keyword("for")) {
        node_id const comp = comprehension_tail(expr_kind::list_comp, first, no_node, line);
        expect_op("]");
        return comp;
      }
      e.items.push_back(first);
      display_items(e, "]");
      return add(std::move(e));
    }
    if (accept_op("{")) {
      if (accept_op("}")) return add(make(expr_kind::dict, line));
      node_id const first = test_or_star();
      if (accept_op(":")) {
        node_id const value = test();
        if (is_keyword("for")) {
          node_id const comp = comprehension_tail(expr_kind::dict_comp, first, value, line);
          expect_op("}");
          return comp;
        }
        expr e = make(expr_kind::dict, line);
        e.items.push_back(first);
        e.items2.push_back(value);
        while (accept_op(",") && !is_op("}")) {
          e.items.push_back(test());
          expect_op(":");
          e.items2.push_back(test());
        }
        expect_op("}");
        return add(std::move(e));
      }
      if (is_keyword("for")) {
        node_id const comp = comprehension_tail(expr_kind::set_comp, first, no_node, line);
        expect_op("}");
        return comp;
      }
      expr e = make(expr_kind::set, line);
      e.items.push_back(first);
      display_items(e, "}");
      return add(std::move(e));
    }
    fail("invalid syntax");
    return no_node;
  }

  constexpr node_id number()
  {
    token const& t = advance();
    std::string digits;
    for (char const c : t.text) {
      if (c != '_') digits += c;
    }
    int base = 10;
    std::size_t first = 0;
    if (digits.size() > 1 && digits[0] == '0' && !is_digit(digits[1]) && digits[1] != '.' && to_lower(digits[1]) != 'e') {
      char const b = to_lower(digits[1]);
      base = b == 'x' ? 16 : b == 'o' ? 8 : 2;
      first = 2;
    } else if (digits.find_first_of(".eE") != std::string::npos) {
      expr e = make(expr_kind::floating, t.line);
      e.text = std::move(digits);
      return add(std::move(e));
    } else if (digits.size() > 1 && digits[0] == '0' && digits.find_first_not_of('0') != std::string::npos) {
      fail("leading zeros in decimal integer literals are not permitted");
      return no_node;
    }
    if (first == digits.size()) {
      fail("invalid number literal");
      return no_node;
    }
    std::int64_t v = 0;
    for (std::size_t i = first; i != digits.size(); ++i) {
      int const d = digit_value(digits[i]);
      if (d >= base) {
        fail("invalid digit '" + std::string(1, digits[i]) + "' in number literal");
        return no_node;
      }
      if (mul_overflow(v, base, v) || add_overflow(v, d, v)) {
        fail("integer literal is too large for constpython's 64-bit int");
        return no_node;
      }
    }
    expr e = make(expr_kind::integer, t.line);
    e.integer = v;
    return add(std::move(e));
  }

  // adjacent string literals, which concatenate; an f-string among them makes the whole an f-string
  constexpr node_id strings()
  {
    int const line = peek().line;
    std::vector<node_id> parts;
    std::string literal;
    bool formatted = false;
    while (!failed() && (check(token_kind::string) || check(token_kind::fstring))) {
      token const& t = advance();
      if (t.kind == token_kind::string) {
        literal += t.value;
      } else {
        formatted = true;
        fstring_parts(t.text, t.raw, t.line, parts, literal);
      }
    }
    if (!formatted) {
      expr e = make(expr_kind::string, line);
      e.text = std::move(literal);
      return add(std::move(e));
    }
    flush_literal(parts, literal, line);
    expr e = make(expr_kind::fstring, line);
    e.items = std::move(parts);
    return add(std::move(e));
  }

  constexpr void flush_literal(std::vector<node_id>& parts, std::string& literal, int const line)
  {
    if (literal.empty()) return;
    expr e = make(expr_kind::string, line);
    e.text = std::exchange(literal, {});
    parts.push_back(add(std::move(e)));
  }

  // Splits an f-string's contents into literal text and replacement fields
  constexpr void fstring_parts(std::string_view const s, bool const raw, int const line, std::vector<node_id>& parts, std::string& literal)
  {
    std::size_t i = 0;
    while (!failed() && i < s.size()) {
      char const c = s[i];
      if (c == '{' && i + 1 < s.size() && s[i + 1] == '{') {
        literal += '{';
        i += 2;
      } else if (c == '}') {
        if (i + 1 < s.size() && s[i + 1] == '}') {
          literal += '}';
          i += 2;
        } else {
          return fail("f-string: single '}' is not allowed");
        }
      } else if (c == '{') {
        flush_literal(parts, literal, line);
        i = replacement_field(s, i + 1, line, parts);
      } else if (c == '\\' && !raw) {
        i = decode_escape(s, i, literal);
      } else {
        literal += c;
        ++i;
      }
    }
  }

  // Parses the replacement field whose contents start at s[i]; returns the index after its '}'
  constexpr std::size_t replacement_field(std::string_view const s, std::size_t const i, int const line, std::vector<node_id>& parts)
  {
    std::size_t j = i;
    int depth = 0;
    char quote = 0;
    for (; j < s.size(); ++j) {
      char const ch = s[j];
      if (quote != 0) {
        if (ch == quote) quote = 0;
      } else if (ch == '\'' || ch == '"') {
        quote = ch;
      } else if (ch == '(' || ch == '[' || ch == '{') {
        ++depth;
      } else if (ch == ')' || ch == ']' || ch == '}') {
        if (depth == 0) break;
        --depth;
      } else if (depth == 0 && (ch == ':' || (ch == '!' && (j + 1 == s.size() || s[j + 1] != '=')))) {
        break;
      }
    }
    expr e = make(expr_kind::formatted, line);
    e.a = sub_expression(s.substr(i, j - i), line);
    if (j < s.size() && s[j] == '!') {
      if (j + 1 < s.size() && (s[j + 1] == 'r' || s[j + 1] == 's')) {
        e.conversion = s[j + 1];
        j += 2;
      } else {
        fail("f-string: invalid conversion character");
        return s.size();
      }
    }
    if (j < s.size() && s[j] == ':') {
      std::size_t k = j + 1;
      int nesting = 0;
      for (; k < s.size(); ++k) {
        if (s[k] == '{') ++nesting;
        if (s[k] == '}') {
          if (nesting == 0) break;
          --nesting;
        }
      }
      std::vector<node_id> spec_parts;
      std::string spec_literal;
      fstring_parts(s.substr(j + 1, k - j - 1), true, line, spec_parts, spec_literal);
      flush_literal(spec_parts, spec_literal, line);
      expr spec = make(expr_kind::fstring, line);
      spec.items = std::move(spec_parts);
      e.b = add(std::move(spec));
      j = k;
    }
    if (j >= s.size() || s[j] != '}') {
      fail("f-string: expecting '}'");
      return s.size();
    }
    parts.push_back(add(std::move(e)));
    return j + 1;
  }

  // Parses the expression of a replacement field with this parser's program and scopes
  constexpr node_id sub_expression(std::string_view src, int const line)
  {
    while (!src.empty() && is_space(src.front())) src.remove_prefix(1);
    if (src.empty()) {
      fail("f-string: valid expression required before '}'");
      return no_node;
    }
    auto toks = tokenize(src);
    if (!toks) {
      if (!err_) err_ = error{toks.error().type, "f-string: " + toks.error().message, line};
      return no_node;
    }
    for (auto& t : *toks) t.line = line;
    auto outer = std::exchange(toks_, std::move(*toks));
    std::size_t const outer_pos = std::exchange(pos_, 0);
    node_id const value = testlist();
    accept(token_kind::newline);
    if (!check(token_kind::end)) fail("f-string: expecting '}'");
    toks_ = std::move(outer);
    pos_ = outer_pos;
    return value;
  }
};

[[nodiscard]] constexpr std::optional<error> parse(std::string_view const src, program& m)
{
  auto toks = tokenize(src);
  if (!toks) return toks.error();
  return parser(std::move(*toks), m).parse_module();
}

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_PARSER_HPP
