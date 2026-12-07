#ifndef YK_CONSTPYTHON_DETAIL_INTERPRETER_HPP
#define YK_CONSTPYTHON_DETAIL_INTERPRETER_HPP

#include <yk/constpython/detail/ast.hpp>
#include <yk/constpython/detail/checked.hpp>
#include <yk/constpython/detail/names.hpp>
#include <yk/constpython/detail/text.hpp>
#include <yk/constpython/detail/value.hpp>
#include <yk/constpython/error.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace yk::constpython::detail {

struct arguments {
  std::vector<value> positional;
  std::vector<std::pair<symbol, value>> keywords;
};

// A tree-walking evaluator. Python exceptions are not C++ exceptions, which constant evaluation
// does not allow before C++26: raising records a pending exception, and every step checks
// failed() and unwinds by returning.
class interpreter {
public:
  constexpr interpreter(program const& m, std::string_view const input, int const recursion_limit) : m_(m), input_(input), recursion_limit_(recursion_limit)
  {
    scopes_.push_back({});
    new_str({});
  }

  [[nodiscard]] constexpr std::optional<error> run()
  {
    exec_block(m_.body, 0);
    if (!exc_) return std::nullopt;
    return error{std::string(spelling(exc_->exception.builtin_name())), str(exc_->exception), exc_->line};
  }

  [[nodiscard]] constexpr std::string& output() noexcept { return out_; }

private:
  enum class flow : std::uint8_t { normal, break_, continue_, return_, raise };

  struct pending {
    value exception;
    int line = 0;
  };

  struct iteration {
    value seq;
    std::size_t index = 0;
    std::int64_t next = 0;
    bool done = false;
  };

  program const& m_;
  std::string_view input_;
  std::size_t input_pos_ = 0;  // what input_ the program has read
  int recursion_limit_;
  std::vector<object> heap_;
  // the contents of str values; owned through pointers, so a reference to one outlives the table's growth
  std::vector<std::unique_ptr<std::string>> strings_;
  std::vector<std::uint32_t> literals_;  // the string of each string literal expression, once evaluated
  std::uint32_t characters_[256] = {};   // one-character strings, which iteration over a str makes often
  std::vector<scope> scopes_;
  std::vector<std::uint32_t> free_scopes_;
  std::optional<pending> exc_;
  std::vector<value> handling_;  // exceptions the enclosing except clauses are handling, innermost last
  value ret_;
  std::string out_;
  int depth_ = 0;
  int line_ = 0;

  // --- exceptions ---

  [[nodiscard]] constexpr bool failed() const noexcept { return exc_.has_value(); }

  [[nodiscard]] constexpr flow status() const noexcept { return failed() ? flow::raise : flow::normal; }

  constexpr value make_exception(name const type, std::vector<value> args)
  {
    value v = new_object(type_tag::exception, items_object(std::move(args)));
    v.i = static_cast<std::int64_t>(type);
    return v;
  }

  constexpr value raise(name const type, std::string message)
  {
    if (!failed()) {
      std::vector<value> args;
      if (!message.empty()) args.push_back(new_str(std::move(message)));
      exc_ = pending{make_exception(type, std::move(args)), line_};
    }
    return {};
  }

  constexpr value raise_value(value exception)
  {
    if (!failed()) exc_ = pending{std::move(exception), line_};
    return {};
  }

  constexpr value type_error(std::string message) { return raise(name::TypeError, std::move(message)); }

  // --- heap ---

  constexpr value new_object(type_tag const tag, object o)
  {
    heap_.push_back(std::move(o));
    value v;
    v.tag = tag;
    v.ref = static_cast<std::uint32_t>(heap_.size() - 1);
    return v;
  }

  constexpr value new_str(std::string text)
  {
    strings_.push_back(std::make_unique<std::string>(std::move(text)));
    value v;
    v.tag = type_tag::str;
    v.ref = static_cast<std::uint32_t>(strings_.size() - 1);
    return v;
  }

  [[nodiscard]] constexpr std::string const& text(value const& v) const { return *strings_[v.ref]; }

  constexpr value literal(node_id const id, std::string const& text)
  {
    if (literals_.empty()) literals_.resize(m_.exprs.size(), no_node);
    if (literals_[id] == no_node) literals_[id] = new_str(text).ref;
    value v;
    v.tag = type_tag::str;
    v.ref = literals_[id];
    return v;
  }

  constexpr value character(char const c)
  {
    auto& cached = characters_[static_cast<unsigned char>(c)];
    // index 0 is never a cached character: the constructor stores the empty string there
    if (cached == 0) cached = new_str(std::string(1, c)).ref;
    value v;
    v.tag = type_tag::str;
    v.ref = cached;
    return v;
  }

  [[nodiscard]] static constexpr object items_object(std::vector<value> xs)
  {
    object o;
    o.items = std::move(xs);
    return o;
  }

  constexpr value new_list(std::vector<value> items) { return new_object(type_tag::list, items_object(std::move(items))); }

  constexpr value new_tuple(std::vector<value> items) { return new_object(type_tag::tuple, items_object(std::move(items))); }

  constexpr value new_dict() { return new_object(type_tag::dict, object{}); }

  // xs holds no two equal elements
  constexpr value new_set(std::vector<value> xs) { return new_object(type_tag::set, items_object(std::move(xs))); }

  [[nodiscard]] constexpr std::vector<value>& items(value const& v) { return heap_[v.ref].items; }

  // --- type names, truth, equality, ordering ---

  [[nodiscard]] constexpr std::string type_name(value const& v) const
  {
    switch (v.tag) {
      case type_tag::none:
        return "NoneType";
      case type_tag::bool_:
        return "bool";
      case type_tag::int_:
        return "int";
      case type_tag::str:
        return "str";
      case type_tag::list:
        return "list";
      case type_tag::tuple:
        return "tuple";
      case type_tag::dict:
        return "dict";
      case type_tag::set:
        return "set";
      case type_tag::range:
        return "range";
      case type_tag::function:
        return "function";
      case type_tag::builtin:
        return is_exception_class(v.builtin_name()) || is_type(v.builtin_name()) ? "type" : "builtin_function_or_method";
      case type_tag::method:
        return "builtin_function_or_method";
      case type_tag::exception:
        return std::string(spelling(v.builtin_name()));
      case type_tag::module:
        return "module";
      case type_tag::file:
        return "_io.TextIOWrapper";
    }
    return "object";
  }

  [[nodiscard]] static constexpr bool is_type(name const n) noexcept
  {
    return n == name::int_ || n == name::str || n == name::bool_ || n == name::list || n == name::tuple || n == name::dict || n == name::set
           || n == name::range;
  }

  [[nodiscard]] static constexpr std::uint64_t magnitude(std::int64_t const v) noexcept
  {
    return v < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(v) : static_cast<std::uint64_t>(v);
  }

  // the number of values start, start + step, ... before stop, computed without overflow
  [[nodiscard]] static constexpr std::int64_t span_length(std::int64_t const start, std::int64_t const stop, std::int64_t const step) noexcept
  {
    if (step > 0 && start < stop)
      return static_cast<std::int64_t>((static_cast<std::uint64_t>(stop) - static_cast<std::uint64_t>(start) - 1) / magnitude(step) + 1);
    if (step < 0 && start > stop)
      return static_cast<std::int64_t>((static_cast<std::uint64_t>(start) - static_cast<std::uint64_t>(stop) - 1) / magnitude(step) + 1);
    return 0;
  }

  [[nodiscard]] static constexpr std::int64_t range_length(object const& r) noexcept { return span_length(r.start, r.stop, r.step); }

  [[nodiscard]] constexpr bool truthy(value const& v) const
  {
    switch (v.tag) {
      case type_tag::none:
        return false;
      case type_tag::bool_:
      case type_tag::int_:
        return v.i != 0;
      case type_tag::str:
        return !text(v).empty();
      case type_tag::list:
      case type_tag::tuple:
      case type_tag::dict:
      case type_tag::set:
        return !heap_[v.ref].items.empty();
      case type_tag::range:
        return range_length(heap_[v.ref]) != 0;
      default:
        return true;
    }
  }

  [[nodiscard]] constexpr bool equals(value const& a, value const& b) const
  {
    if (a.is_int() && b.is_int()) return a.i == b.i;
    if (a.tag != b.tag) return false;
    switch (a.tag) {
      case type_tag::none:
        return true;
      case type_tag::str:
        return text(a) == text(b);
      case type_tag::list:
      case type_tag::tuple: {
        if (a.ref == b.ref) return true;
        auto const& x = heap_[a.ref].items;
        auto const& y = heap_[b.ref].items;
        if (x.size() != y.size()) return false;
        for (std::size_t i = 0; i != x.size(); ++i) {
          if (!equals(x[i], y[i])) return false;
        }
        return true;
      }
      case type_tag::dict: {
        if (a.ref == b.ref) return true;
        auto const& x = heap_[a.ref];
        if (x.items.size() != heap_[b.ref].items.size()) return false;
        for (std::size_t i = 0; i != x.items.size(); ++i) {
          auto const j = find_key(b.ref, x.items[i]);
          if (!j || !equals(x.values[i], heap_[b.ref].values[*j])) return false;
        }
        return true;
      }
      case type_tag::set:
        return a.ref == b.ref || (heap_[a.ref].items.size() == heap_[b.ref].items.size() && subset(a, b));
      case type_tag::range: {
        // ranges are equal when they produce the same values
        auto const& x = heap_[a.ref];
        auto const& y = heap_[b.ref];
        std::int64_t const n = range_length(x);
        if (n != range_length(y)) return false;
        return n == 0 || (x.start == y.start && (n == 1 || x.step == y.step));
      }
      case type_tag::builtin:
      case type_tag::module:
        return a.i == b.i;
      default:
        return a.ref == b.ref;
    }
  }

  // a < b, raising TypeError for unordered types; op is the operator the program used
  [[nodiscard]] constexpr bool less(value const& a, value const& b, std::string_view const op = "<")
  {
    if (a.is_int() && b.is_int()) return a.i < b.i;
    if (a.tag == type_tag::str && b.tag == type_tag::str) return text(a) < text(b);
    if (a.tag == b.tag && (a.tag == type_tag::list || a.tag == type_tag::tuple)) {
      std::size_t const n = (std::min)(heap_[a.ref].items.size(), heap_[b.ref].items.size());
      for (std::size_t i = 0; i != n; ++i) {
        value const x = heap_[a.ref].items[i];
        value const y = heap_[b.ref].items[i];
        if (!equals(x, y)) return less(x, y, op);
      }
      return heap_[a.ref].items.size() < heap_[b.ref].items.size();
    }
    if (a.tag == type_tag::set && b.tag == type_tag::set) return heap_[a.ref].items.size() < heap_[b.ref].items.size() && subset(a, b);
    type_error("'" + std::string(op) + "' not supported between instances of '" + type_name(a) + "' and '" + type_name(b) + "'");
    return false;
  }

  [[nodiscard]] constexpr bool hashable(value const& v) const
  {
    if (v.tag == type_tag::list || v.tag == type_tag::dict || v.tag == type_tag::set) return false;
    if (v.tag == type_tag::tuple) {
      for (auto const& x : heap_[v.ref].items) {
        if (!hashable(x)) return false;
      }
    }
    return true;
  }

  // role is what v is used as, and is empty where CPython's message names none
  constexpr bool check_hashable(value const& v, std::string_view const role = "dict key")
  {
    if (hashable(v)) return true;
    std::string const unhashable = "unhashable type: '" + type_name(v) + "'";
    type_error(role.empty() ? unhashable : "cannot use '" + type_name(v) + "' as a " + std::string(role) + " (" + unhashable + ")");
    return false;
  }

  [[nodiscard]] constexpr std::optional<std::size_t> find_key(std::uint32_t const dict, value const& key) const
  {
    auto const& keys = heap_[dict].items;
    for (std::size_t i = 0; i != keys.size(); ++i) {
      if (equals(keys[i], key)) return i;
    }
    return std::nullopt;
  }

  // every element of the set a is in the set b
  [[nodiscard]] constexpr bool subset(value const& a, value const& b) const
  {
    for (auto const& x : heap_[a.ref].items) {
      if (!find_key(b.ref, x)) return false;
    }
    return true;
  }

  constexpr void set_add(std::vector<value>& elements, value x) const
  {
    for (auto const& y : elements) {
      if (equals(x, y)) return;
    }
    elements.push_back(std::move(x));
  }

  constexpr void dict_set(std::uint32_t const dict, value key, value v)
  {
    if (auto const i = find_key(dict, key)) {
      heap_[dict].values[*i] = std::move(v);
    } else {
      heap_[dict].items.push_back(std::move(key));
      heap_[dict].values.push_back(std::move(v));
    }
  }

  // --- conversion to text ---

  [[nodiscard]] static constexpr std::string quote(std::string_view const s)
  {
    char const q = s.find('\'') != std::string_view::npos && s.find('"') == std::string_view::npos ? '"' : '\'';
    std::string r(1, q);
    for (char const c : s) {
      if (c == q || c == '\\') {
        r += '\\';
        r += c;
      } else if (c == '\n') {
        r += "\\n";
      } else if (c == '\r') {
        r += "\\r";
      } else if (c == '\t') {
        r += "\\t";
      } else if (static_cast<unsigned char>(c) < 0x20 || c == 0x7f) {
        r += "\\x";
        r += "0123456789abcdef"[static_cast<unsigned char>(c) >> 4];
        r += "0123456789abcdef"[static_cast<unsigned char>(c) & 0xf];
      } else {
        r += c;
      }
    }
    r += q;
    return r;
  }

  constexpr void repr_into(std::string& out, value const& v, std::vector<std::uint32_t>& active) const
  {
    auto const is_active = [&] {
      for (auto const r : active) {
        if (r == v.ref) return true;
      }
      return false;
    };
    auto const sequence = [&](char const open, char const close, bool const one_comma) {
      if (is_active()) {
        out += open;
        out += "...";
        out += close;
        return;
      }
      active.push_back(v.ref);
      out += open;
      auto const& xs = heap_[v.ref].items;
      for (std::size_t i = 0; i != xs.size(); ++i) {
        if (i != 0) out += ", ";
        repr_into(out, xs[i], active);
      }
      if (one_comma && xs.size() == 1) out += ',';
      out += close;
      active.pop_back();
    };
    switch (v.tag) {
      case type_tag::none:
        out += "None";
        return;
      case type_tag::bool_:
        out += v.i != 0 ? "True" : "False";
        return;
      case type_tag::int_:
        out += to_decimal(v.i);
        return;
      case type_tag::str:
        out += quote(text(v));
        return;
      case type_tag::list:
        return sequence('[', ']', false);
      case type_tag::tuple:
        return sequence('(', ')', true);
      case type_tag::dict: {
        if (is_active()) {
          out += "{...}";
          return;
        }
        active.push_back(v.ref);
        out += '{';
        auto const& d = heap_[v.ref];
        for (std::size_t i = 0; i != d.items.size(); ++i) {
          if (i != 0) out += ", ";
          repr_into(out, d.items[i], active);
          out += ": ";
          repr_into(out, d.values[i], active);
        }
        out += '}';
        active.pop_back();
        return;
      }
      // a set holds only hashable values, which cannot contain it
      case type_tag::set:
        if (heap_[v.ref].items.empty()) {
          out += "set()";
          return;
        }
        return sequence('{', '}', false);
      case type_tag::range: {
        auto const& r = heap_[v.ref];
        out += "range(" + to_decimal(r.start) + ", " + to_decimal(r.stop);
        if (r.step != 1) out += ", " + to_decimal(r.step);
        out += ')';
        return;
      }
      case type_tag::function:
        out += "<function " + std::string(m_.symbols[m_.functions[heap_[v.ref].function].sym]) + ">";
        return;
      case type_tag::builtin:
        if (is_exception_class(v.builtin_name()) || is_type(v.builtin_name())) {
          out += "<class '" + std::string(spelling(v.builtin_name())) + "'>";
        } else {
          out += "<built-in function " + std::string(spelling(v.builtin_name())) + ">";
        }
        return;
      case type_tag::method: {
        auto const& m = heap_[v.ref];
        out += "<built-in method " + std::string(m_.symbols[m.function]) + " of " + type_name(m.items[0]) + " object>";
        return;
      }
      case type_tag::exception: {
        out += spelling(v.builtin_name());
        auto const& args = heap_[v.ref].items;
        out += '(';
        for (std::size_t i = 0; i != args.size(); ++i) {
          if (i != 0) out += ", ";
          repr_into(out, args[i], active);
        }
        out += ')';
        return;
      }
      case type_tag::module:
        out += "<module '" + std::string(spelling(v.builtin_name())) + "' (built-in)>";
        return;
      case type_tag::file:
        out += "<_io.TextIOWrapper name='<stdin>' mode='r' encoding='utf-8'>";
        return;
    }
  }

  [[nodiscard]] constexpr std::string repr(value const& v) const
  {
    std::string out;
    std::vector<std::uint32_t> active;
    repr_into(out, v, active);
    return out;
  }

  [[nodiscard]] constexpr std::string str(value const& v) const
  {
    if (v.tag == type_tag::str) return text(v);
    if (v.tag == type_tag::exception) {
      auto const& args = heap_[v.ref].items;
      if (args.empty()) return {};
      if (args.size() == 1) return v.builtin_name() == name::KeyError ? repr(args[0]) : str(args[0]);
      std::string out = "(";
      for (std::size_t i = 0; i != args.size(); ++i) {
        if (i != 0) out += ", ";
        out += repr(args[i]);
      }
      return out + ")";
    }
    return repr(v);
  }

  // Applies a format specification, [[fill]align][sign][#][0][width][,|_][.precision][type], to v
  constexpr std::string format(value const& v, std::string_view const spec)
  {
    if (spec.empty()) return str(v);
    std::size_t i = 0;
    char fill = ' ';
    char align = 0;
    auto const is_align = [](char const c) { return c == '<' || c == '>' || c == '^' || c == '='; };
    if (spec.size() >= 2 && is_align(spec[1])) {
      fill = spec[0];
      align = spec[1];
      i = 2;
    } else if (is_align(spec[0])) {
      align = spec[0];
      i = 1;
    }
    char sign = 0;
    if (i < spec.size() && (spec[i] == '+' || spec[i] == '-' || spec[i] == ' ')) sign = spec[i++];
    bool const alternate = i < spec.size() && spec[i] == '#';
    if (alternate) ++i;
    if (i < spec.size() && spec[i] == '0') {
      if (align == 0) {
        fill = '0';
        align = '=';
      }
      ++i;
    }
    std::size_t width = 0;
    while (i < spec.size() && is_digit(spec[i])) width = width * 10 + static_cast<std::size_t>(spec[i++] - '0');
    char grouping = 0;
    if (i < spec.size() && (spec[i] == ',' || spec[i] == '_')) grouping = spec[i++];
    std::optional<std::size_t> precision;
    if (i < spec.size() && spec[i] == '.') {
      ++i;
      precision = 0;
      while (i < spec.size() && is_digit(spec[i])) *precision = *precision * 10 + static_cast<std::size_t>(spec[i++] - '0');
    }
    char type = 0;
    if (i < spec.size()) type = spec[i++];
    if (i != spec.size()) {
      raise(name::ValueError, "Invalid format specifier '" + std::string(spec) + "' for object of type '" + type_name(v) + "'");
      return {};
    }

    std::string prefix;  // sign and base prefix, which '=' alignment pads after
    std::string body;
    if (v.is_int()) {
      if (precision) {
        raise(name::ValueError, "Precision not allowed in integer format specifier");
        return {};
      }
      if (grouping == ',' && type != 0 && type != 'd') {
        raise(name::ValueError, std::string("Cannot specify ',' with '") + type + "'.");
        return {};
      }
      int base = 10;
      switch (type) {
        case 0:
        case 'd':
        case 'n':
          break;
        case 'b':
          base = 2;
          break;
        case 'o':
          base = 8;
          break;
        case 'x':
        case 'X':
          base = 16;
          break;
        case 'c':
          if (v.i < 0 || v.i > 0x10FFFF) {
            raise(name::OverflowError, "%c arg not in range(0x110000)");
            return {};
          }
          append_utf8(body, static_cast<std::uint32_t>(v.i));
          break;
        default:
          raise(name::ValueError, std::string("Unknown format code '") + type + "' for object of type '" + type_name(v) + "'");
          return {};
      }
      if (type != 'c') {
        body = magnitude_digits(v.i, base);
        if (type == 'X') {
          for (char& c : body) c = to_upper(c);
        }
        if (grouping != 0) {
          std::size_t const group = base == 10 ? 3 : 4;
          std::string grouped;
          for (std::size_t k = 0; k != body.size(); ++k) {
            if (k != 0 && (body.size() - k) % group == 0) grouped += grouping;
            grouped += body[k];
          }
          body = std::move(grouped);
        }
        if (v.i < 0) {
          prefix = "-";
        } else if (sign == '+' || sign == ' ') {
          prefix = std::string(1, sign);
        }
        if (alternate && base != 10) prefix += base == 2 ? "0b" : base == 8 ? "0o" : type == 'X' ? "0X" : "0x";
      }
      if (align == 0) align = '>';
    } else if (v.tag == type_tag::str) {
      if (type != 0 && type != 's') {
        raise(name::ValueError, std::string("Unknown format code '") + type + "' for object of type 'str'");
        return {};
      }
      if (sign != 0) {
        raise(name::ValueError, "Sign not allowed in string format specifier");
        return {};
      }
      if (align == '=') {
        raise(name::ValueError, "'=' alignment not allowed in string format specifier");
        return {};
      }
      body = precision && *precision < text(v).size() ? text(v).substr(0, *precision) : text(v);
      if (align == 0) align = '<';
    } else {
      type_error("unsupported format string passed to " + type_name(v) + ".__format__");
      return {};
    }

    std::size_t const length = prefix.size() + body.size();
    if (width <= length) return prefix + body;
    std::size_t const pad = width - length;
    switch (align) {
      case '<':
        return prefix + body + std::string(pad, fill);
      case '^':
        return std::string(pad / 2, fill) + prefix + body + std::string(pad - pad / 2, fill);
      case '=':
        return prefix + std::string(pad, fill) + body;
      default:
        return std::string(pad, fill) + prefix + body;
    }
  }

  // --- stdin ---

  // Consumes the next n characters of the input, or limit of them when 0 <= limit < n
  constexpr std::string take_input(std::size_t n, std::int64_t const limit)
  {
    if (limit >= 0) n = (std::min)(n, static_cast<std::size_t>(limit));
    std::string out(input_.substr(input_pos_, n));
    input_pos_ += n;
    return out;
  }

  constexpr std::string read_input(std::int64_t const limit) { return take_input(input_.size() - input_pos_, limit); }

  // the next line of the input, with its newline
  constexpr std::string read_line(std::int64_t const limit)
  {
    std::size_t const newline = input_.find('\n', input_pos_);
    return take_input(newline == std::string_view::npos ? input_.size() - input_pos_ : newline + 1 - input_pos_, limit);
  }

  // --- iteration ---

  [[nodiscard]] static constexpr bool is_iterable(type_tag const tag) noexcept
  {
    return tag == type_tag::str || tag == type_tag::list || tag == type_tag::tuple || tag == type_tag::dict || tag == type_tag::set || tag == type_tag::range
           || tag == type_tag::file;
  }

  constexpr bool begin_iteration(value const& v, iteration& it)
  {
    if (!is_iterable(v.tag)) {
      type_error("'" + type_name(v) + "' object is not iterable");
      return false;
    }
    it = iteration{v};
    if (v.tag == type_tag::range) it.next = heap_[v.ref].start;
    return true;
  }

  constexpr bool next(iteration& it, value& out)
  {
    if (it.done) return false;
    switch (it.seq.tag) {
      case type_tag::str:
        if (it.index >= text(it.seq).size()) return false;
        out = character(text(it.seq)[it.index++]);
        return true;
      case type_tag::list:
      case type_tag::tuple:
      case type_tag::dict:
      case type_tag::set: {
        auto const& xs = heap_[it.seq.ref].items;
        if (it.index >= xs.size()) return false;
        out = xs[it.index++];
        return true;
      }
      case type_tag::range: {
        auto const& r = heap_[it.seq.ref];
        if (r.step > 0 ? it.next >= r.stop : it.next <= r.stop) return false;
        out = value::integer(it.next);
        it.done = add_overflow(it.next, r.step, it.next);
        return true;
      }
      case type_tag::file: {
        std::string line = read_line(-1);
        if (line.empty()) return false;
        out = new_str(std::move(line));
        return true;
      }
      default:
        return false;
    }
  }

  constexpr std::optional<std::vector<value>> collect(value const& v)
  {
    if (v.tag == type_tag::list || v.tag == type_tag::tuple) return heap_[v.ref].items;
    iteration it;
    if (!begin_iteration(v, it)) return std::nullopt;
    std::vector<value> xs;
    value x;
    while (next(it, x)) xs.push_back(std::move(x));
    return xs;
  }

  // --- operators ---

  constexpr value overflow() { return raise(name::OverflowError, "integer overflow: constpython's int is 64-bit"); }

  constexpr value float_unsupported() { return raise(name::NotImplementedError, "float is not supported by constpython"); }

  constexpr value int_binary(binary_op const op, value const& a, value const& b)
  {
    std::int64_t const x = a.i;
    std::int64_t const y = b.i;
    std::int64_t r = 0;
    switch (op) {
      case binary_op::add:
        if (add_overflow(x, y, r)) return overflow();
        return value::integer(r);
      case binary_op::sub:
        if (sub_overflow(x, y, r)) return overflow();
        return value::integer(r);
      case binary_op::mul:
        if (mul_overflow(x, y, r)) return overflow();
        return value::integer(r);
      case binary_op::floordiv: {
        if (y == 0) return raise(name::ZeroDivisionError, "division by zero");
        if (x == (std::numeric_limits<std::int64_t>::min)() && y == -1) return overflow();
        std::int64_t q = x / y;
        if (x % y != 0 && ((x < 0) != (y < 0))) --q;
        return value::integer(q);
      }
      case binary_op::mod: {
        if (y == 0) return raise(name::ZeroDivisionError, "division by zero");
        if (y == -1) return value::integer(0);
        std::int64_t m = x % y;
        if (m != 0 && ((m < 0) != (y < 0))) m += y;
        return value::integer(m);
      }
      case binary_op::pow: {
        if (y < 0) return float_unsupported();
        std::int64_t base = x;
        std::int64_t result = 1;
        for (std::int64_t e = y; e != 0; e >>= 1) {
          if ((e & 1) != 0 && mul_overflow(result, base, result)) return overflow();
          if (e > 1 && mul_overflow(base, base, base)) return overflow();
        }
        return value::integer(result);
      }
      case binary_op::lshift:
        if (y < 0) return raise(name::ValueError, "negative shift count");
        if (x == 0) return value::integer(0);
        if (y >= 63 || ((x << y) >> y) != x) return overflow();
        return value::integer(x << y);
      case binary_op::rshift:
        if (y < 0) return raise(name::ValueError, "negative shift count");
        return value::integer(y >= 63 ? (x < 0 ? -1 : 0) : x >> y);
      case binary_op::bitand_:
      case binary_op::bitor_:
      case binary_op::bitxor: {
        r = op == binary_op::bitand_ ? (x & y) : op == binary_op::bitor_ ? (x | y) : (x ^ y);
        return a.tag == type_tag::bool_ && b.tag == type_tag::bool_ ? value::boolean(r != 0) : value::integer(r);
      }
      case binary_op::truediv:
        return float_unsupported();
      case binary_op::matmul:
        break;
    }
    return type_error("unsupported operand type(s) for @: '" + type_name(a) + "' and '" + type_name(b) + "'");
  }

  [[nodiscard]] static constexpr std::string_view operator_spelling(binary_op const op) noexcept
  {
    constexpr std::string_view spellings[] = {"+", "-", "*", "/", "//", "%", "**", "<<", ">>", "&", "|", "^", "@"};
    return spellings[static_cast<std::size_t>(op)];
  }

  constexpr value repeat(value const& seq, std::int64_t const n)
  {
    std::size_t const count = n < 0 ? 0 : static_cast<std::size_t>(n);
    if (seq.tag == type_tag::str) {
      std::string r;
      for (std::size_t k = 0; k != count; ++k) r += text(seq);
      return new_str(std::move(r));
    }
    std::vector<value> r;
    for (std::size_t k = 0; k != count; ++k) r.insert(r.end(), heap_[seq.ref].items.begin(), heap_[seq.ref].items.end());
    return seq.tag == type_tag::list ? new_list(std::move(r)) : new_tuple(std::move(r));
  }

  [[nodiscard]] static constexpr bool is_set_operator(binary_op const op) noexcept
  {
    return op == binary_op::bitor_ || op == binary_op::bitand_ || op == binary_op::sub || op == binary_op::bitxor;
  }

  // the elements of a | b, a & b, a - b or a ^ b for sets a and b, in a's order and then b's
  [[nodiscard]] constexpr std::vector<value> set_binary(binary_op const op, value const& a, value const& b) const
  {
    std::vector<value> r;
    for (auto const& x : heap_[a.ref].items) {
      if (op == binary_op::bitor_ || (op == binary_op::bitand_) == find_key(b.ref, x).has_value()) r.push_back(x);
    }
    if (op == binary_op::bitor_ || op == binary_op::bitxor) {
      for (auto const& y : heap_[b.ref].items) {
        if (!find_key(a.ref, y)) r.push_back(y);
      }
    }
    return r;
  }

  constexpr value binary(binary_op const op, value const& a, value const& b)
  {
    if (a.is_int() && b.is_int()) return int_binary(op, a, b);
    bool const a_seq = a.tag == type_tag::str || a.tag == type_tag::list || a.tag == type_tag::tuple;
    bool const b_seq = b.tag == type_tag::str || b.tag == type_tag::list || b.tag == type_tag::tuple;
    if (op == binary_op::add && a_seq) {
      if (a.tag != b.tag) return type_error("can only concatenate " + type_name(a) + " (not \"" + type_name(b) + "\") to " + type_name(a));
      if (a.tag == type_tag::str) return new_str(text(a) + text(b));
      std::vector<value> r = heap_[a.ref].items;
      r.insert(r.end(), heap_[b.ref].items.begin(), heap_[b.ref].items.end());
      return a.tag == type_tag::list ? new_list(std::move(r)) : new_tuple(std::move(r));
    }
    if (a.tag == type_tag::set && b.tag == type_tag::set && is_set_operator(op)) return new_set(set_binary(op, a, b));
    if (op == binary_op::mul && (a_seq || b_seq)) {
      if (a_seq && b.is_int()) return repeat(a, b.i);
      if (b_seq && a.is_int()) return repeat(b, a.i);
      return type_error("can't multiply sequence by non-int of type '" + type_name(a_seq ? b : a) + "'");
    }
    return type_error("unsupported operand type(s) for " + std::string(operator_spelling(op)) + ": '" + type_name(a) + "' and '" + type_name(b) + "'");
  }

  constexpr value unary(unary_op const op, value const& a)
  {
    if (a.is_int()) {
      switch (op) {
        case unary_op::neg:
          if (a.i == (std::numeric_limits<std::int64_t>::min)()) return overflow();
          return value::integer(-a.i);
        case unary_op::pos:
          return value::integer(a.i);
        case unary_op::invert:
          return value::integer(~a.i);
      }
    }
    char const* const spellings[] = {"-", "+", "~"};
    return type_error(std::string("bad operand type for unary ") + spellings[static_cast<std::size_t>(op)] + ": '" + type_name(a) + "'");
  }

  constexpr bool contains_value(value const& container, value const& x)
  {
    switch (container.tag) {
      case type_tag::str:
        if (x.tag != type_tag::str) {
          type_error("'in <string>' requires string as left operand, not " + type_name(x));
          return false;
        }
        return text(container).find(text(x)) != std::string::npos;
      case type_tag::list:
      case type_tag::tuple:
        for (auto const& y : heap_[container.ref].items) {
          if (equals(x, y)) return true;
        }
        return false;
      case type_tag::dict:
      case type_tag::set:
        if (!check_hashable(x, container.tag == type_tag::set ? "set element" : "dict key")) return false;
        return find_key(container.ref, x).has_value();
      case type_tag::range: {
        if (!x.is_int()) return false;
        auto const& r = heap_[container.ref];
        bool const inside = r.step > 0 ? r.start <= x.i && x.i < r.stop : r.stop < x.i && x.i <= r.start;
        // inside, x.i is past r.start in the step's direction, so the unsigned difference is exact
        std::uint64_t const offset = r.step > 0 ? static_cast<std::uint64_t>(x.i) - static_cast<std::uint64_t>(r.start)
                                                : static_cast<std::uint64_t>(r.start) - static_cast<std::uint64_t>(x.i);
        return inside && offset % magnitude(r.step) == 0;
      }
      case type_tag::file: {
        // consumes the lines up to the one found, as iteration does
        iteration it;
        static_cast<void>(begin_iteration(container, it));
        value line;
        while (next(it, line)) {
          if (equals(line, x)) return true;
        }
        return false;
      }
      default:
        type_error("argument of type '" + type_name(container) + "' is not a container or iterable");
        return false;
    }
  }

  constexpr bool compare(compare_op const op, value const& a, value const& b)
  {
    // subset order is partial, so <= is not the negation of >
    if (a.tag == type_tag::set && b.tag == type_tag::set) {
      if (op == compare_op::le) return subset(a, b);
      if (op == compare_op::ge) return subset(b, a);
    }
    switch (op) {
      case compare_op::eq:
        return equals(a, b);
      case compare_op::ne:
        return !equals(a, b);
      case compare_op::lt:
        return less(a, b, "<");
      case compare_op::gt:
        return less(b, a, ">");
      case compare_op::le:
        return !less(b, a, "<=");
      case compare_op::ge:
        return !less(a, b, ">=");
      case compare_op::in:
        return contains_value(b, a);
      case compare_op::not_in:
        return !contains_value(b, a);
      case compare_op::is:
      case compare_op::is_not: {
        bool const same =
            a.tag == b.tag && (a.tag >= type_tag::list && a.tag != type_tag::builtin && a.tag != type_tag::module ? a.ref == b.ref : equals(a, b));
        return (op == compare_op::is) == same;
      }
    }
    return false;
  }

  // --- indexing ---

  // the position of a sequence index, raising IndexError when it is out of range
  constexpr std::optional<std::size_t> sequence_index(value const& seq, value const& index, std::size_t const size, std::string_view const out_of_range)
  {
    if (!index.is_int()) {
      if (seq.tag == type_tag::str) {
        type_error("string indices must be integers, not '" + type_name(index) + "'");
      } else {
        type_error(type_name(seq) + " indices must be integers or slices, not " + type_name(index));
      }
      return std::nullopt;
    }
    std::int64_t i = index.i;
    if (i < 0) i += static_cast<std::int64_t>(size);
    if (i < 0 || i >= static_cast<std::int64_t>(size)) {
      raise(name::IndexError, std::string(out_of_range));
      return std::nullopt;
    }
    return static_cast<std::size_t>(i);
  }

  constexpr value get_item(value const& obj, value const& index)
  {
    switch (obj.tag) {
      case type_tag::str: {
        auto const i = sequence_index(obj, index, text(obj).size(), "string index out of range");
        if (!i) return {};
        return character(text(obj)[*i]);
      }
      case type_tag::list:
      case type_tag::tuple: {
        auto const i =
            sequence_index(obj, index, heap_[obj.ref].items.size(), obj.tag == type_tag::list ? "list index out of range" : "tuple index out of range");
        if (!i) return {};
        return heap_[obj.ref].items[*i];
      }
      case type_tag::range: {
        auto const& r = heap_[obj.ref];
        auto const i = sequence_index(obj, index, static_cast<std::size_t>(range_length(r)), "range object index out of range");
        if (!i) return {};
        return value::integer(heap_[obj.ref].start + static_cast<std::int64_t>(*i) * heap_[obj.ref].step);
      }
      case type_tag::dict: {
        if (!check_hashable(index)) return {};
        if (auto const i = find_key(obj.ref, index)) return heap_[obj.ref].values[*i];
        return raise_value(make_exception(name::KeyError, {index}));
      }
      default:
        return type_error("'" + type_name(obj) + "' object is not subscriptable");
    }
  }

  constexpr void set_item(value const& obj, value const& index, value v)
  {
    if (obj.tag == type_tag::list) {
      if (auto const i = sequence_index(obj, index, heap_[obj.ref].items.size(), "list assignment index out of range")) heap_[obj.ref].items[*i] = std::move(v);
    } else if (obj.tag == type_tag::dict) {
      if (check_hashable(index)) dict_set(obj.ref, index, std::move(v));
    } else {
      type_error("'" + type_name(obj) + "' object does not support item assignment");
    }
  }

  constexpr void del_item(value const& obj, value const& index)
  {
    if (obj.tag == type_tag::list) {
      if (auto const i = sequence_index(obj, index, heap_[obj.ref].items.size(), "list assignment index out of range")) {
        heap_[obj.ref].items.erase(heap_[obj.ref].items.begin() + static_cast<std::ptrdiff_t>(*i));
      }
    } else if (obj.tag == type_tag::dict) {
      if (!check_hashable(index)) return;
      if (auto const i = find_key(obj.ref, index)) {
        heap_[obj.ref].items.erase(heap_[obj.ref].items.begin() + static_cast<std::ptrdiff_t>(*i));
        heap_[obj.ref].values.erase(heap_[obj.ref].values.begin() + static_cast<std::ptrdiff_t>(*i));
      } else {
        raise_value(make_exception(name::KeyError, {index}));
      }
    } else {
      type_error("'" + type_name(obj) + "' object does not support item deletion");
    }
  }

  struct slice_bounds {
    std::int64_t start = 0;
    std::int64_t stop = 0;
    std::int64_t step = 1;
  };

  // The positions a slice selects from a sequence of the given size, as Python's slice.indices
  constexpr std::optional<slice_bounds> slice_indices(expr const& e, std::uint32_t const s, std::size_t const size)
  {
    auto const bound = [&](node_id const id) -> std::optional<std::optional<std::int64_t>> {
      if (id == no_node) return std::optional<std::int64_t>{};
      value const v = eval(id, s);
      if (failed()) return std::nullopt;
      if (v.tag == type_tag::none) return std::optional<std::int64_t>{};
      if (!v.is_int()) {
        type_error("slice indices must be integers or None or have an __index__ method");
        return std::nullopt;
      }
      return std::optional<std::int64_t>{v.i};
    };
    auto const lower = bound(e.a);
    if (!lower) return std::nullopt;
    auto const upper = bound(e.b);
    if (!upper) return std::nullopt;
    auto const step = bound(e.c);
    if (!step) return std::nullopt;
    slice_bounds r;
    r.step = step->value_or(1);
    if (r.step == 0) {
      raise(name::ValueError, "slice step cannot be zero");
      return std::nullopt;
    }
    // as CPython does, so the step can be negated
    r.step = (std::max)(r.step, -(std::numeric_limits<std::int64_t>::max)());
    auto const n = static_cast<std::int64_t>(size);
    std::int64_t const low = r.step > 0 ? 0 : -1;
    std::int64_t const high = r.step > 0 ? n : n - 1;
    auto const adjust = [&](std::optional<std::int64_t> const b, std::int64_t const fallback) {
      if (!b) return fallback;
      std::int64_t x = *b;
      if (x < 0) x += n;
      return x < low ? low : x > high ? high : x;
    };
    r.start = adjust(*lower, r.step > 0 ? low : high);
    r.stop = adjust(*upper, r.step > 0 ? high : low);
    return r;
  }

  constexpr value get_slice(value const& obj, expr const& e, std::uint32_t const s)
  {
    if (obj.tag != type_tag::str && obj.tag != type_tag::list && obj.tag != type_tag::tuple) {
      return type_error("'" + type_name(obj) + "' object is not subscriptable");
    }
    std::size_t const size = obj.tag == type_tag::str ? text(obj).size() : heap_[obj.ref].items.size();
    auto const b = slice_indices(e, s, size);
    if (!b) return {};
    std::string chars;
    std::vector<value> xs;
    std::int64_t const count = span_length(b->start, b->stop, b->step);
    for (std::int64_t k = 0; k != count; ++k) {
      // within [0, size), so it does not overflow
      std::int64_t const i = b->start + k * b->step;
      if (obj.tag == type_tag::str) {
        chars += text(obj)[static_cast<std::size_t>(i)];
      } else {
        xs.push_back(heap_[obj.ref].items[static_cast<std::size_t>(i)]);
      }
    }
    if (obj.tag == type_tag::str) return new_str(std::move(chars));
    return obj.tag == type_tag::list ? new_list(std::move(xs)) : new_tuple(std::move(xs));
  }

  constexpr void set_slice(value const& obj, expr const& e, std::uint32_t const s, value const& v)
  {
    if (obj.tag != type_tag::list) {
      type_error("'" + type_name(obj) + "' object does not support item assignment");
      return;
    }
    auto const b = slice_indices(e, s, heap_[obj.ref].items.size());
    if (!b) return;
    auto xs = collect(v);
    if (!xs) return;
    if (b->step != 1) {
      raise(name::NotImplementedError, "assignment to an extended slice is not supported by constpython");
      return;
    }
    auto& items = heap_[obj.ref].items;
    std::int64_t const stop = (std::max)(b->start, b->stop);
    items.erase(items.begin() + b->start, items.begin() + stop);
    items.insert(items.begin() + b->start, xs->begin(), xs->end());
  }

  // --- variables ---

  [[nodiscard]] constexpr value const* find_var(std::uint32_t const s, symbol const sym) const
  {
    for (auto const& [k, v] : scopes_[s].vars) {
      if (k == sym) return &v;
    }
    return nullptr;
  }

  constexpr void set_var(std::uint32_t const s, symbol const sym, value v)
  {
    for (auto& [k, x] : scopes_[s].vars) {
      if (k == sym) {
        x = std::move(v);
        return;
      }
    }
    scopes_[s].vars.emplace_back(sym, std::move(v));
  }

  [[nodiscard]] constexpr function_def const* function_of(std::uint32_t const s) const
  {
    return scopes_[s].function == no_function ? nullptr : &m_.functions[scopes_[s].function];
  }

  [[nodiscard]] constexpr std::string symbol_name(symbol const sym) const { return std::string(m_.symbols[sym]); }

  constexpr value lookup(symbol const sym, std::uint32_t const s)
  {
    auto const* f = function_of(s);
    if (f == nullptr || !contains(f->globals, sym)) {
      for (std::uint32_t t = s; t != 0; t = scopes_[t].parent) {
        if (auto const* v = find_var(t, sym)) return *v;
        if (auto const* g = function_of(t); g != nullptr && contains(g->locals, sym)) {
          if (t == s) return raise(name::UnboundLocalError, "cannot access local variable '" + symbol_name(sym) + "' where it is not associated with a value");
          return raise(name::NameError, "cannot access free variable '" + symbol_name(sym) + "' where it is not associated with a value in enclosing scope");
        }
      }
    }
    if (auto const* v = find_var(0, sym)) return *v;
    if (sym < symbol_of(first_non_builtin)) return value::builtin(static_cast<name>(sym));
    return raise(name::NameError, "name '" + symbol_name(sym) + "' is not defined");
  }

  // the scope an assignment to sym in s binds in, following global and nonlocal declarations
  [[nodiscard]] constexpr std::uint32_t binding_scope(symbol const sym, std::uint32_t const s) const
  {
    auto const* f = function_of(s);
    if (f == nullptr) return s;
    if (contains(f->globals, sym)) return 0;
    if (contains(f->nonlocals, sym)) {
      for (std::uint32_t t = scopes_[s].parent; t != 0; t = scopes_[t].parent) {
        if (auto const* g = function_of(t); g != nullptr && contains(g->locals, sym)) return t;
      }
    }
    return s;
  }

  constexpr void assign(symbol const sym, value v, std::uint32_t const s) { set_var(binding_scope(sym, s), sym, std::move(v)); }

  constexpr void assign_target(node_id const target, value const& v, std::uint32_t const s)
  {
    expr const& e = m_.exprs[target];
    switch (e.kind) {
      case expr_kind::name:
        assign(e.sym, v, s);
        return;
      case expr_kind::tuple:
      case expr_kind::list: {
        if (!is_iterable(v.tag)) {
          type_error("cannot unpack non-iterable " + type_name(v) + " object");
          return;
        }
        auto xs = collect(v);
        if (!xs) return;
        std::size_t star = e.items.size();
        for (std::size_t i = 0; i != e.items.size(); ++i) {
          if (m_.exprs[e.items[i]].kind == expr_kind::starred) star = i;
        }
        std::size_t const n = e.items.size();
        if (star == n) {
          if (xs->size() > n) {
            raise(
                name::ValueError, "too many values to unpack (expected " + to_decimal(static_cast<std::int64_t>(n)) + ", got "
                                      + to_decimal(static_cast<std::int64_t>(xs->size())) + ")"
            );
            return;
          }
          if (xs->size() < n) {
            raise(
                name::ValueError, "not enough values to unpack (expected " + to_decimal(static_cast<std::int64_t>(n)) + ", got "
                                      + to_decimal(static_cast<std::int64_t>(xs->size())) + ")"
            );
            return;
          }
          for (std::size_t i = 0; i != n && !failed(); ++i) assign_target(e.items[i], (*xs)[i], s);
          return;
        }
        if (xs->size() < n - 1) {
          raise(
              name::ValueError, "not enough values to unpack (expected at least " + to_decimal(static_cast<std::int64_t>(n - 1)) + ", got "
                                    + to_decimal(static_cast<std::int64_t>(xs->size())) + ")"
          );
          return;
        }
        std::size_t const rest = xs->size() - (n - 1);
        for (std::size_t i = 0; i != star && !failed(); ++i) assign_target(e.items[i], (*xs)[i], s);
        if (failed()) return;
        assign_target(
            m_.exprs[e.items[star]].a, new_list({xs->begin() + static_cast<std::ptrdiff_t>(star), xs->begin() + static_cast<std::ptrdiff_t>(star + rest)}), s
        );
        for (std::size_t i = star + 1; i != n && !failed(); ++i) assign_target(e.items[i], (*xs)[i - 1 + rest], s);
        return;
      }
      case expr_kind::subscript: {
        value const obj = eval(e.a, s);
        if (failed()) return;
        if (m_.exprs[e.b].kind == expr_kind::slice) return set_slice(obj, m_.exprs[e.b], s, v);
        value const index = eval(e.b, s);
        if (failed()) return;
        set_item(obj, index, v);
        return;
      }
      case expr_kind::attribute: {
        value const obj = eval(e.a, s);
        if (failed()) return;
        raise(name::AttributeError, "'" + type_name(obj) + "' object attribute '" + symbol_name(e.sym) + "' is read-only");
        return;
      }
      default:
        type_error("cannot assign to this expression");
        return;
    }
  }

  constexpr void delete_target(node_id const target, std::uint32_t const s)
  {
    expr const& e = m_.exprs[target];
    switch (e.kind) {
      case expr_kind::name: {
        auto& vars = scopes_[binding_scope(e.sym, s)].vars;
        for (auto it = vars.begin(); it != vars.end(); ++it) {
          if (it->first == e.sym) {
            vars.erase(it);
            return;
          }
        }
        raise(name::NameError, "name '" + symbol_name(e.sym) + "' is not defined");
        return;
      }
      case expr_kind::tuple:
      case expr_kind::list:
        for (node_id const item : e.items) {
          delete_target(item, s);
          if (failed()) return;
        }
        return;
      case expr_kind::subscript: {
        value const obj = eval(e.a, s);
        if (failed()) return;
        if (m_.exprs[e.b].kind == expr_kind::slice) {
          if (obj.tag != type_tag::list) {
            type_error("'" + type_name(obj) + "' object does not support item deletion");
            return;
          }
          auto const b = slice_indices(m_.exprs[e.b], s, heap_[obj.ref].items.size());
          if (!b) return;
          std::vector<value> kept;
          auto const& xs = heap_[obj.ref].items;
          for (std::int64_t i = 0; i != static_cast<std::int64_t>(xs.size()); ++i) {
            bool const selected =
                b->step > 0 ? b->start <= i && i < b->stop && (i - b->start) % b->step == 0 : b->stop < i && i <= b->start && (b->start - i) % -b->step == 0;
            if (!selected) kept.push_back(xs[static_cast<std::size_t>(i)]);
          }
          heap_[obj.ref].items = std::move(kept);
          return;
        }
        value const index = eval(e.b, s);
        if (failed()) return;
        del_item(obj, index);
        return;
      }
      default:
        type_error("cannot delete this expression");
        return;
    }
  }

  // --- scopes and calls ---

  constexpr std::uint32_t new_scope(std::uint32_t const parent, std::uint32_t const function)
  {
    if (!free_scopes_.empty()) {
      std::uint32_t const s = free_scopes_.back();
      free_scopes_.pop_back();
      scopes_[s].parent = parent;
      scopes_[s].function = function;
      scopes_[s].captured = false;
      return s;
    }
    scopes_.push_back({{}, parent, function, false});
    return static_cast<std::uint32_t>(scopes_.size() - 1);
  }

  // Reuses a finished call's scope, unless a closure made during the call still refers to it
  constexpr void release_scope(std::uint32_t const s)
  {
    if (scopes_[s].captured) return;
    scopes_[s].vars.clear();
    free_scopes_.push_back(s);
  }

  constexpr value make_function(std::uint32_t const function, std::uint32_t const s)
  {
    function_def const& f = m_.functions[function];
    object o;
    o.function = function;
    o.closure = s;
    for (auto const* params : {&f.params, &f.kwonly}) {
      for (auto const& p : *params) {
        if (p.default_value == no_node) continue;
        o.items.push_back(eval(p.default_value, s));
        if (failed()) return {};
      }
    }
    for (std::uint32_t t = s; t != 0 && !scopes_[t].captured; t = scopes_[t].parent) scopes_[t].captured = true;
    return new_object(type_tag::function, std::move(o));
  }

  constexpr value call_function(value const& callee, arguments& args)
  {
    std::uint32_t const function = heap_[callee.ref].function;
    function_def const& f = m_.functions[function];
    if (depth_ >= recursion_limit_) return raise(name::RecursionError, "maximum recursion depth exceeded");
    auto const fname = [&] { return symbol_name(f.sym) + "()"; };
    std::size_t const n = f.params.size();
    std::size_t const positional = args.positional.size();
    if (positional > n && f.vararg == no_symbol) {
      return type_error(
          fname() + " takes " + to_decimal(static_cast<std::int64_t>(n)) + " positional argument" + (n == 1 ? "" : "s") + " but "
          + to_decimal(static_cast<std::int64_t>(positional)) + (positional == 1 ? " was" : " were") + " given"
      );
    }

    // binds straight into the call's scope, whose variables are then exactly the parameters bound so far
    std::uint32_t const s = new_scope(heap_[callee.ref].closure, function);
    auto const fail = [&](std::string message) {
      release_scope(s);
      return type_error(fname() + " " + std::move(message));
    };
    for (std::size_t i = 0; i != (std::min)(n, positional); ++i) scopes_[s].vars.emplace_back(f.params[i].sym, args.positional[i]);
    if (f.vararg != no_symbol) {
      std::vector<value> rest;
      if (positional > n) rest.assign(args.positional.begin() + static_cast<std::ptrdiff_t>(n), args.positional.end());
      set_var(s, f.vararg, new_tuple(std::move(rest)));
    }
    if (f.kwarg != no_symbol) set_var(s, f.kwarg, new_dict());
    for (auto const& [sym, v] : args.keywords) {
      bool const is_param = sym != f.vararg && sym != f.kwarg && contains_param(f, sym);
      if (!is_param) {
        if (f.kwarg == no_symbol) return fail("got an unexpected keyword argument '" + symbol_name(sym) + "'");
        dict_set(find_var(s, f.kwarg)->ref, new_str(symbol_name(sym)), v);
      } else if (find_var(s, sym) != nullptr) {
        return fail("got multiple values for argument '" + symbol_name(sym) + "'");
      } else {
        scopes_[s].vars.emplace_back(sym, v);
      }
    }
    std::size_t next_default = 0;
    for (std::size_t i = 0; i != n + f.kwonly.size(); ++i) {
      parameter const& p = i < n ? f.params[i] : f.kwonly[i - n];
      bool const has_default = p.default_value != no_node;
      if (find_var(s, p.sym) == nullptr) {
        if (!has_default) return fail("missing 1 required " + std::string(i < n ? "positional" : "keyword-only") + " argument: '" + symbol_name(p.sym) + "'");
        scopes_[s].vars.emplace_back(p.sym, heap_[callee.ref].items[next_default]);
      }
      if (has_default) ++next_default;
    }

    ++depth_;
    int const caller_line = line_;
    flow const result = exec_block(f.body, s);
    line_ = caller_line;
    --depth_;
    release_scope(s);
    if (result == flow::return_) return std::exchange(ret_, value{});
    return {};
  }

  [[nodiscard]] static constexpr bool contains_param(function_def const& f, symbol const sym) noexcept
  {
    for (auto const* params : {&f.params, &f.kwonly}) {
      for (auto const& p : *params) {
        if (p.sym == sym) return true;
      }
    }
    return false;
  }

  constexpr value call(value const& callee, arguments args)
  {
    switch (callee.tag) {
      case type_tag::function:
        return call_function(callee, args);
      case type_tag::builtin:
        return call_builtin(callee.builtin_name(), args);
      case type_tag::method: {
        value const self = heap_[callee.ref].items[0];
        return call_method(self, heap_[callee.ref].function, args);
      }
      default:
        return type_error("'" + type_name(callee) + "' object is not callable");
    }
  }

  constexpr value call1(value const& callee, value arg)
  {
    arguments args;
    args.positional.push_back(std::move(arg));
    return call(callee, std::move(args));
  }

  constexpr bool eval_arguments(expr const& e, std::uint32_t const s, arguments& args)
  {
    for (node_id const id : e.items) {
      if (m_.exprs[id].kind == expr_kind::starred) {
        value const v = eval(m_.exprs[id].a, s);
        if (failed()) return false;
        auto xs = collect(v);
        if (!xs) return false;
        args.positional.insert(args.positional.end(), xs->begin(), xs->end());
      } else {
        args.positional.push_back(eval(id, s));
        if (failed()) return false;
      }
    }
    for (std::size_t i = 0; i != e.keywords.size(); ++i) {
      args.keywords.emplace_back(e.keywords[i], eval(e.items2[i], s));
      if (failed()) return false;
    }
    return true;
  }

  // --- builtins ---

  // Removes the named keyword argument, if given
  [[nodiscard]] static constexpr std::optional<value> take_keyword(arguments& args, name const n)
  {
    for (auto it = args.keywords.begin(); it != args.keywords.end(); ++it) {
      if (it->first == symbol_of(n)) {
        value v = std::move(it->second);
        args.keywords.erase(it);
        return v;
      }
    }
    return std::nullopt;
  }

  // Checks the argument count and that every keyword argument was taken
  constexpr bool check_arity(std::string_view const fname, arguments const& args, std::size_t const min, std::size_t const max)
  {
    if (!args.keywords.empty()) {
      type_error("'" + symbol_name(args.keywords.front().first) + "' is an invalid keyword argument for " + std::string(fname) + "()");
      return false;
    }
    std::size_t const n = args.positional.size();
    if (n < min || n > max) {
      std::string expected = min == max ? "exactly " + to_decimal(static_cast<std::int64_t>(min))
                             : n < min  ? "at least " + to_decimal(static_cast<std::int64_t>(min))
                                        : "at most " + to_decimal(static_cast<std::int64_t>(max));
      type_error(
          std::string(fname) + "() takes " + expected + " argument" + ((std::max)(min, n < min ? min : max) == 1 ? "" : "s") + " ("
          + to_decimal(static_cast<std::int64_t>(n)) + " given)"
      );
      return false;
    }
    return true;
  }

  // Checks the arguments of a function taking at most one, positional-only, argument
  constexpr bool check_optional_argument(std::string_view const fname, std::string_view const qualified_name, arguments const& args)
  {
    if (!args.keywords.empty()) {
      type_error(std::string(qualified_name) + "() takes no keyword arguments");
      return false;
    }
    if (args.positional.size() > 1) {
      type_error(std::string(fname) + " expected at most 1 argument, got " + to_decimal(static_cast<std::int64_t>(args.positional.size())));
      return false;
    }
    return true;
  }

  constexpr std::optional<std::int64_t> as_index(value const& v)
  {
    if (v.is_int()) return v.i;
    type_error("'" + type_name(v) + "' object cannot be interpreted as an integer");
    return std::nullopt;
  }

  constexpr value parse_int(std::string_view text, std::int64_t base)
  {
    std::string const original = std::string(text);
    auto const invalid = [&] { return raise(name::ValueError, "invalid literal for int() with base " + to_decimal(base) + ": " + quote(original)); };
    if (base != 0 && (base < 2 || base > 36)) return raise(name::ValueError, "int() base must be >= 2 and <= 36, or 0");
    while (!text.empty() && is_space(text.front())) text.remove_prefix(1);
    while (!text.empty() && is_space(text.back())) text.remove_suffix(1);
    bool negative = false;
    if (!text.empty() && (text[0] == '+' || text[0] == '-')) {
      negative = text[0] == '-';
      text.remove_prefix(1);
    }
    if (text.size() >= 2 && text[0] == '0') {
      char const p = to_lower(text[1]);
      std::int64_t const prefixed = p == 'x' ? 16 : p == 'o' ? 8 : p == 'b' ? 2 : 0;
      if (prefixed != 0 && (base == 0 || base == prefixed)) {
        base = prefixed;
        text.remove_prefix(2);
        if (!text.empty() && text[0] == '_') text.remove_prefix(1);
      }
    }
    if (base == 0) base = 10;
    if (text.empty()) return invalid();
    // the magnitude accumulates negatively, so INT64_MIN parses
    std::int64_t v = 0;
    bool previous_underscore = true;
    for (char const c : text) {
      if (c == '_') {
        if (previous_underscore) return invalid();
        previous_underscore = true;
        continue;
      }
      previous_underscore = false;
      int const d = digit_value(c);
      if (d >= base) return invalid();
      if (mul_overflow(v, base, v) || sub_overflow(v, d, v)) return overflow();
    }
    if (previous_underscore) return invalid();
    if (!negative) {
      if (v == (std::numeric_limits<std::int64_t>::min)()) return overflow();
      v = -v;
    }
    return value::integer(v);
  }

  // Sorts xs stably by key(x), or by x itself when key is None
  constexpr void sort_values(std::vector<value>& xs, value const& key, bool const reverse)
  {
    std::vector<value> keys;
    for (auto const& x : xs) {
      keys.push_back(key.tag == type_tag::none ? x : call1(key, x));
      if (failed()) return;
    }
    std::vector<std::size_t> order(xs.size());
    for (std::size_t i = 0; i != order.size(); ++i) order[i] = i;
    std::vector<std::size_t> merged(order.size());
    for (std::size_t width = 1; width < order.size(); width *= 2) {
      for (std::size_t lo = 0; lo < order.size(); lo += 2 * width) {
        std::size_t const mid = (std::min)(lo + width, order.size());
        std::size_t const hi = (std::min)(lo + 2 * width, order.size());
        std::size_t i = lo;
        std::size_t j = mid;
        std::size_t k = lo;
        while (i < mid && j < hi) {
          // the right run goes first only when strictly before, which keeps the sort stable
          bool const right_first = reverse ? less(keys[order[i]], keys[order[j]]) : less(keys[order[j]], keys[order[i]]);
          if (failed()) return;
          merged[k++] = right_first ? order[j++] : order[i++];
        }
        while (i < mid) merged[k++] = order[i++];
        while (j < hi) merged[k++] = order[j++];
      }
      order.swap(merged);
    }
    std::vector<value> sorted;
    for (std::size_t const i : order) sorted.push_back(std::move(xs[i]));
    xs = std::move(sorted);
  }

  constexpr value min_max(name const which, arguments& args)
  {
    std::string_view const fname = spelling(which);
    value const key = take_keyword(args, name::key).value_or(value{});
    if (!args.keywords.empty() || args.positional.empty()) {
      check_arity(fname, args, 1, static_cast<std::size_t>(-1));
      return {};
    }
    std::vector<value> xs;
    if (args.positional.size() == 1) {
      auto c = collect(args.positional[0]);
      if (!c) return {};
      xs = std::move(*c);
      if (xs.empty()) return raise(name::ValueError, std::string(fname) + "() iterable argument is empty");
    } else {
      xs = std::move(args.positional);
    }
    value best = xs[0];
    value best_key = key.tag == type_tag::none ? best : call1(key, best);
    for (std::size_t i = 1; i != xs.size() && !failed(); ++i) {
      value k = key.tag == type_tag::none ? xs[i] : call1(key, xs[i]);
      if (failed()) return {};
      bool const better = which == name::min ? less(k, best_key) : less(best_key, k);
      if (better) {
        best = xs[i];
        best_key = std::move(k);
      }
    }
    if (failed()) return {};
    return best;
  }

  constexpr bool isinstance(value const& obj, value const& cls)
  {
    if (cls.tag == type_tag::tuple) {
      for (auto const& c : std::vector<value>(heap_[cls.ref].items)) {
        if (isinstance(obj, c)) return true;
        if (failed()) return false;
      }
      return false;
    }
    if (cls.tag == type_tag::builtin) {
      name const n = cls.builtin_name();
      if (is_exception_class(n)) return obj.tag == type_tag::exception && is_subclass(obj.builtin_name(), n);
      switch (n) {
        case name::int_:
          return obj.is_int();
        case name::bool_:
          return obj.tag == type_tag::bool_;
        case name::str:
          return obj.tag == type_tag::str;
        case name::list:
          return obj.tag == type_tag::list;
        case name::tuple:
          return obj.tag == type_tag::tuple;
        case name::dict:
          return obj.tag == type_tag::dict;
        case name::set:
          return obj.tag == type_tag::set;
        case name::range:
          return obj.tag == type_tag::range;
        default:
          break;
      }
    }
    type_error("isinstance() arg 2 must be a type, a tuple of types, or a union");
    return false;
  }

  constexpr value call_builtin(name const n, arguments& args)
  {
    std::string_view const fname = spelling(n);
    auto& a = args.positional;
    if (is_exception_class(n)) {
      if (!args.keywords.empty()) return type_error(std::string(fname) + "() takes no keyword arguments");
      return make_exception(n, std::move(a));
    }
    switch (n) {
      case name::print: {
        auto const sep = take_keyword(args, name::sep);
        auto const end = take_keyword(args, name::end);
        if (!check_arity(fname, args, 0, static_cast<std::size_t>(-1))) return {};
        for (auto const* option : {&sep, &end}) {
          if (*option && (*option)->tag != type_tag::none && (*option)->tag != type_tag::str) {
            return type_error(std::string(option == &sep ? "sep" : "end") + " must be None or a string, not " + type_name(**option));
          }
        }
        std::string const separator = sep && sep->tag == type_tag::str ? text(*sep) : " ";
        for (std::size_t i = 0; i != a.size(); ++i) {
          if (i != 0) out_ += separator;
          out_ += str(a[i]);
        }
        out_ += end && end->tag == type_tag::str ? text(*end) : "\n";
        return {};
      }
      case name::len: {
        if (!check_arity(fname, args, 1, 1)) return {};
        value const& x = a[0];
        if (x.tag == type_tag::str) return value::integer(static_cast<std::int64_t>(text(x).size()));
        if (x.tag == type_tag::list || x.tag == type_tag::tuple || x.tag == type_tag::dict || x.tag == type_tag::set)
          return value::integer(static_cast<std::int64_t>(heap_[x.ref].items.size()));
        if (x.tag == type_tag::range) return value::integer(range_length(heap_[x.ref]));
        return type_error("object of type '" + type_name(x) + "' has no len()");
      }
      case name::range: {
        if (!check_arity(fname, args, 1, 3)) return {};
        object r;
        std::int64_t bounds[3] = {0, 0, 1};
        for (std::size_t i = 0; i != a.size(); ++i) {
          auto const v = as_index(a[i]);
          if (!v) return {};
          bounds[a.size() == 1 ? 1 : i] = *v;
        }
        if (bounds[2] == 0) return raise(name::ValueError, "range() arg 3 must not be zero");
        r.start = bounds[0];
        r.stop = bounds[1];
        r.step = bounds[2];
        return new_object(type_tag::range, std::move(r));
      }
      case name::str:
        if (!check_arity(fname, args, 0, 1)) return {};
        return new_str(a.empty() ? std::string() : str(a[0]));
      case name::repr:
        if (!check_arity(fname, args, 1, 1)) return {};
        return new_str(repr(a[0]));
      case name::input: {
        if (!check_optional_argument(fname, fname, args)) return {};
        if (!a.empty()) out_ += str(a[0]);
        if (input_pos_ == input_.size()) return raise(name::EOFError, "EOF when reading a line");
        std::string line = read_line(-1);
        if (line.back() == '\n') line.pop_back();
        return new_str(std::move(line));
      }
      case name::format: {
        if (!check_arity(fname, args, 1, 2)) return {};
        if (a.size() == 2 && a[1].tag != type_tag::str) return type_error("format() argument 2 must be str, not " + type_name(a[1]));
        std::string r = format(a[0], a.size() == 2 ? std::string_view(text(a[1])) : std::string_view());
        if (failed()) return {};
        return new_str(std::move(r));
      }
      case name::int_: {
        if (!check_arity(fname, args, 0, 2)) return {};
        if (a.empty()) return value::integer(0);
        if (a.size() == 2) {
          if (a[0].tag != type_tag::str) return type_error("int() can't convert non-string with explicit base");
          auto const base = as_index(a[1]);
          if (!base) return {};
          return parse_int(text(a[0]), *base);
        }
        if (a[0].is_int()) return value::integer(a[0].i);
        if (a[0].tag == type_tag::str) return parse_int(text(a[0]), 10);
        return type_error("int() argument must be a string, a bytes-like object or a real number, not '" + type_name(a[0]) + "'");
      }
      case name::bool_:
        if (!check_arity(fname, args, 0, 1)) return {};
        return value::boolean(!a.empty() && truthy(a[0]));
      case name::list:
      case name::tuple: {
        if (!check_arity(fname, args, 0, 1)) return {};
        std::vector<value> xs;
        if (!a.empty()) {
          auto c = collect(a[0]);
          if (!c) return {};
          xs = std::move(*c);
        }
        return n == name::list ? new_list(std::move(xs)) : new_tuple(std::move(xs));
      }
      case name::dict: {
        auto keyword_args = std::move(args.keywords);
        args.keywords.clear();
        if (!check_arity(fname, args, 0, 1)) return {};
        value d = new_dict();
        if (!a.empty() && !update_dict(d, a[0])) return {};
        for (auto& [sym, v] : keyword_args) dict_set(d.ref, new_str(symbol_name(sym)), std::move(v));
        return d;
      }
      case name::set: {
        if (!check_optional_argument(fname, fname, args)) return {};
        if (a.empty()) return new_set({});
        auto xs = set_elements(a[0]);
        if (!xs) return {};
        return new_set(std::move(*xs));
      }
      case name::abs:
        if (!check_arity(fname, args, 1, 1)) return {};
        if (!a[0].is_int()) return type_error("bad operand type for abs(): '" + type_name(a[0]) + "'");
        return a[0].i < 0 ? unary(unary_op::neg, a[0]) : value::integer(a[0].i);
      case name::min:
      case name::max:
        return min_max(n, args);
      case name::sum: {
        auto start = take_keyword(args, name::start);
        if (!check_arity(fname, args, 1, 2)) return {};
        value acc = a.size() == 2 ? a[1] : start.value_or(value::integer(0));
        if (acc.tag == type_tag::str) return type_error("sum() can't sum strings [use ''.join(seq) instead]");
        auto xs = collect(a[0]);
        if (!xs) return {};
        for (auto const& x : *xs) {
          acc = binary(binary_op::add, acc, x);
          if (failed()) return {};
        }
        return acc;
      }
      case name::sorted: {
        value const key = take_keyword(args, name::key).value_or(value{});
        value const reverse = take_keyword(args, name::reverse).value_or(value::boolean(false));
        if (!check_arity(fname, args, 1, 1)) return {};
        auto xs = collect(a[0]);
        if (!xs) return {};
        sort_values(*xs, key, truthy(reverse));
        if (failed()) return {};
        return new_list(std::move(*xs));
      }
      case name::reversed: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto xs = collect(a[0]);
        if (!xs) return {};
        return new_list({xs->rbegin(), xs->rend()});
      }
      case name::enumerate: {
        auto const start = take_keyword(args, name::start);
        if (!check_arity(fname, args, 1, 2)) return {};
        auto first = a.size() == 2 ? as_index(a[1]) : start ? as_index(*start) : std::optional<std::int64_t>(0);
        if (!first) return {};
        auto xs = collect(a[0]);
        if (!xs) return {};
        std::vector<value> pairs;
        for (std::size_t i = 0; i != xs->size(); ++i) pairs.push_back(new_tuple({value::integer(*first + static_cast<std::int64_t>(i)), std::move((*xs)[i])}));
        return new_list(std::move(pairs));
      }
      case name::zip:
      case name::map: {
        if (!check_arity(fname, args, n == name::map ? 2 : 0, static_cast<std::size_t>(-1))) return {};
        std::size_t const first = n == name::map ? 1 : 0;
        std::vector<std::vector<value>> columns;
        std::size_t length = static_cast<std::size_t>(-1);
        for (std::size_t i = first; i != a.size(); ++i) {
          auto xs = collect(a[i]);
          if (!xs) return {};
          length = (std::min)(length, xs->size());
          columns.push_back(std::move(*xs));
        }
        if (columns.empty()) length = 0;
        std::vector<value> r;
        for (std::size_t k = 0; k != length; ++k) {
          arguments row;
          for (auto& column : columns) row.positional.push_back(column[k]);
          r.push_back(n == name::zip ? new_tuple(std::move(row.positional)) : call(a[0], std::move(row)));
          if (failed()) return {};
        }
        return new_list(std::move(r));
      }
      case name::filter: {
        if (!check_arity(fname, args, 2, 2)) return {};
        auto xs = collect(a[1]);
        if (!xs) return {};
        std::vector<value> r;
        for (auto& x : *xs) {
          bool const keep = a[0].tag == type_tag::none ? truthy(x) : truthy(call1(a[0], x));
          if (failed()) return {};
          if (keep) r.push_back(std::move(x));
        }
        return new_list(std::move(r));
      }
      case name::any:
      case name::all: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto xs = collect(a[0]);
        if (!xs) return {};
        for (auto const& x : *xs) {
          if (truthy(x) == (n == name::any)) return value::boolean(n == name::any);
        }
        return value::boolean(n == name::all);
      }
      case name::chr: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto const cp = as_index(a[0]);
        if (!cp) return {};
        if (*cp < 0 || *cp > 0x10FFFF) return raise(name::ValueError, "chr() arg not in range(0x110000)");
        std::string r;
        append_utf8(r, static_cast<std::uint32_t>(*cp));
        return new_str(std::move(r));
      }
      case name::ord: {
        if (!check_arity(fname, args, 1, 1)) return {};
        if (a[0].tag != type_tag::str) return type_error("ord() expected string of length 1, but " + type_name(a[0]) + " found");
        std::string const& s = text(a[0]);
        auto const lead = s.empty() ? 0u : static_cast<unsigned char>(s[0]);
        std::size_t const length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
        if (s.size() != length)
          return type_error("ord() expected a character, but string of length " + to_decimal(static_cast<std::int64_t>(s.size())) + " found");
        std::uint32_t cp = length == 1 ? lead : lead & (0x7Fu >> length);
        for (std::size_t i = 1; i != length; ++i) cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3Fu);
        return value::integer(cp);
      }
      case name::divmod: {
        if (!check_arity(fname, args, 2, 2)) return {};
        value q = binary(binary_op::floordiv, a[0], a[1]);
        if (failed()) return {};
        value m = binary(binary_op::mod, a[0], a[1]);
        if (failed()) return {};
        return new_tuple({std::move(q), std::move(m)});
      }
      case name::pow: {
        if (!check_arity(fname, args, 2, 3)) return {};
        if (a.size() == 2) return binary(binary_op::pow, a[0], a[1]);
        if (!a[0].is_int() || !a[1].is_int() || !a[2].is_int()) return type_error("pow() 3rd argument not allowed unless all arguments are integers");
        if (a[2].i == 0) return raise(name::ValueError, "pow() 3rd argument cannot be 0");
        if (a[1].i < 0) return raise(name::NotImplementedError, "pow() with a negative exponent and a modulus is not supported by constpython");
        // in unsigned arithmetic modulo |m|, so no product overflows
        std::uint64_t const m = a[2].i < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(a[2].i) : static_cast<std::uint64_t>(a[2].i);
        auto const add_mod = [m](std::uint64_t const x, std::uint64_t const y) { return x >= m - y ? x - (m - y) : x + y; };
        auto const mul_mod = [&](std::uint64_t x, std::uint64_t y) {
          std::uint64_t r = 0;
          for (; y != 0; y >>= 1, x = add_mod(x, x)) {
            if ((y & 1) != 0) r = add_mod(r, x);
          }
          return r;
        };
        std::uint64_t const magnitude = (a[0].i < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(a[0].i) : static_cast<std::uint64_t>(a[0].i)) % m;
        std::uint64_t base = a[0].i < 0 && magnitude != 0 ? m - magnitude : magnitude;
        std::uint64_t result = 1 % m;
        for (std::int64_t e = a[1].i; e != 0; e >>= 1, base = mul_mod(base, base)) {
          if ((e & 1) != 0) result = mul_mod(result, base);
        }
        // Python gives a nonzero result the modulus's sign
        if (a[2].i < 0 && result != 0) return value::integer(static_cast<std::int64_t>(result - m));
        return value::integer(static_cast<std::int64_t>(result));
      }
      case name::hex:
      case name::bin:
      case name::oct: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto const v = as_index(a[0]);
        if (!v) return {};
        int const base = n == name::hex ? 16 : n == name::bin ? 2 : 8;
        return new_str(std::string(*v < 0 ? "-" : "") + (base == 16 ? "0x" : base == 2 ? "0b" : "0o") + magnitude_digits(*v, base));
      }
      case name::isinstance:
        if (!check_arity(fname, args, 2, 2)) return {};
        return value::boolean(isinstance(a[0], a[1]));
      default:
        return type_error("'" + std::string(fname) + "' is not callable");
    }
  }

  // Adds the pairs of a dict or an iterable of pairs to the dict d
  constexpr bool update_dict(value const& d, value const& source)
  {
    if (source.tag == type_tag::dict) {
      auto const keys = heap_[source.ref].items;
      auto const values = heap_[source.ref].values;
      for (std::size_t i = 0; i != keys.size(); ++i) dict_set(d.ref, keys[i], values[i]);
      return true;
    }
    auto xs = collect(source);
    if (!xs) return false;
    for (std::size_t i = 0; i != xs->size(); ++i) {
      auto pair = collect((*xs)[i]);
      if (!pair) return false;
      if (pair->size() != 2) {
        raise(
            name::ValueError, "dictionary update sequence element #" + to_decimal(static_cast<std::int64_t>(i)) + " has length "
                                  + to_decimal(static_cast<std::int64_t>(pair->size())) + "; 2 is required"
        );
        return false;
      }
      if (!check_hashable((*pair)[0])) return false;
      dict_set(d.ref, (*pair)[0], (*pair)[1]);
    }
    return true;
  }

  // Calls f on each element of an iterable as it reads it, checked as a set element, and returns
  // whether every one passed. A set's elements are copied first, so f may change that set.
  template<class F>
  constexpr bool for_each_set_element(value const& source, F const& f)
  {
    if (source.tag == type_tag::set) {
      for (auto const& x : std::vector<value>(heap_[source.ref].items)) f(x);
      return true;
    }
    iteration it;
    if (!begin_iteration(source, it)) return false;
    value x;
    while (next(it, x)) {
      if (!check_hashable(x, "set element")) return false;
      f(x);
    }
    return true;
  }

  // The distinct elements of an iterable, each checked as a set element
  constexpr std::optional<std::vector<value>> set_elements(value const& source)
  {
    if (source.tag == type_tag::set) return heap_[source.ref].items;
    std::vector<value> r;
    if (!for_each_set_element(source, [&](value const& x) { set_add(r, x); })) return std::nullopt;
    return r;
  }

  // The elements of self also in other, in self's order. Like CPython, it hashes other's elements
  // without naming their role, and stops once it has found every element of self.
  constexpr std::optional<std::vector<value>> set_intersection(std::vector<value> const& self, value const& other)
  {
    std::vector<bool> found(self.size());
    if (other.tag == type_tag::set) {
      for (std::size_t i = 0; i != self.size(); ++i) found[i] = find_key(other.ref, self[i]).has_value();
    } else {
      iteration it;
      if (!begin_iteration(other, it)) return std::nullopt;
      std::size_t count = 0;
      value y;
      while (next(it, y)) {
        if (!check_hashable(y, "")) return std::nullopt;
        for (std::size_t i = 0; i != self.size(); ++i) {
          if (!found[i] && equals(self[i], y)) {
            found[i] = true;
            ++count;
          }
        }
        if (count == self.size() && count != 0) break;
      }
    }
    std::vector<value> r;
    for (std::size_t i = 0; i != self.size(); ++i) {
      if (found[i]) r.push_back(self[i]);
    }
    return r;
  }

  // --- modules ---

  // the module a dotted path names; sys is the only one, and is not a package
  constexpr value import_module(std::vector<symbol> const& path)
  {
    if (path.front() != symbol_of(name::sys)) return raise(name::ModuleNotFoundError, "No module named '" + symbol_name(path.front()) + "'");
    if (path.size() > 1) return raise(name::ModuleNotFoundError, "No module named 'sys." + symbol_name(path[1]) + "'; 'sys' is not a package");
    value v;
    v.tag = type_tag::module;
    v.i = static_cast<std::int64_t>(name::sys);
    return v;
  }

  // an attribute of sys, whose only one is stdin
  [[nodiscard]] static constexpr std::optional<value> module_attribute(symbol const sym)
  {
    if (sym != symbol_of(name::stdin_)) return std::nullopt;
    value v;
    v.tag = type_tag::file;
    return v;
  }

  constexpr flow exec_import_from(stmt const& st, std::uint32_t const s)
  {
    if (st.relative) {
      raise(name::ImportError, "attempted relative import with no known parent package");
      return flow::raise;
    }
    static_cast<void>(import_module(st.from));
    if (failed()) return flow::raise;
    if (st.aliases.empty()) {
      assign(symbol_of(name::stdin_), *module_attribute(symbol_of(name::stdin_)), s);
      return flow::normal;
    }
    for (auto const& alias : st.aliases) {
      symbol const sym = alias.path.front();
      auto const v = module_attribute(sym);
      if (!v) {
        raise(name::ImportError, "cannot import name '" + symbol_name(sym) + "' from 'sys' (unknown location)");
        return flow::raise;
      }
      assign(alias.as != no_symbol ? alias.as : sym, *v, s);
    }
    return flow::normal;
  }

  // --- methods ---

  [[nodiscard]] static constexpr bool has_method(type_tag const tag, symbol const sym) noexcept
  {
    if (sym >= symbol_of(name::count_)) return false;
    switch (static_cast<name>(sym)) {
      case name::append:
      case name::insert:
      case name::extend:
      case name::reverse:
      case name::sort:
        return tag == type_tag::list;
      case name::remove:
        return tag == type_tag::list || tag == type_tag::set;
      case name::pop:
      case name::clear:
      case name::copy:
        return tag == type_tag::list || tag == type_tag::dict || tag == type_tag::set;
      case name::index:
      case name::count:
        return tag == type_tag::list || tag == type_tag::tuple || tag == type_tag::str;
      case name::join:
      case name::split:
      case name::strip:
      case name::lstrip:
      case name::rstrip:
      case name::upper:
      case name::lower:
      case name::replace:
      case name::startswith:
      case name::endswith:
      case name::find:
      case name::isdigit:
      case name::isalpha:
      case name::isspace:
        return tag == type_tag::str;
      case name::get:
      case name::keys:
      case name::values:
      case name::items:
      case name::setdefault:
        return tag == type_tag::dict;
      case name::update:
        return tag == type_tag::dict || tag == type_tag::set;
      case name::add:
      case name::discard:
      case name::union_:
      case name::intersection:
      case name::difference:
      case name::symmetric_difference:
      case name::intersection_update:
      case name::difference_update:
      case name::symmetric_difference_update:
      case name::issubset:
      case name::issuperset:
      case name::isdisjoint:
        return tag == type_tag::set;
      case name::read:
      case name::readline:
      case name::readlines:
        return tag == type_tag::file;
      default:
        return false;
    }
  }

  constexpr value attribute(value const& obj, symbol const sym)
  {
    if (obj.tag == type_tag::module) {
      if (auto v = module_attribute(sym)) return *v;
      return raise(name::AttributeError, "module '" + std::string(spelling(obj.builtin_name())) + "' has no attribute '" + symbol_name(sym) + "'");
    }
    if (!has_method(obj.tag, sym)) return raise(name::AttributeError, "'" + type_name(obj) + "' object has no attribute '" + symbol_name(sym) + "'");
    object o;
    o.items.push_back(obj);
    o.function = sym;
    return new_object(type_tag::method, std::move(o));
  }

  constexpr value call_method(value const& self, symbol const sym, arguments& args)
  {
    if (!has_method(self.tag, sym)) return raise(name::AttributeError, "'" + type_name(self) + "' object has no attribute '" + symbol_name(sym) + "'");
    auto const n = static_cast<name>(sym);
    std::string const fname = type_name(self) + "." + symbol_name(sym);
    auto& a = args.positional;
    if (self.tag == type_tag::str) return str_method(text(self), n, fname, args);
    if (self.tag == type_tag::dict) return dict_method(self, n, fname, args);
    if (self.tag == type_tag::set) return set_method(self, n, fname, args);
    if (self.tag == type_tag::file) return file_method(n, args);

    // a list or tuple
    switch (n) {
      case name::append:
        if (!check_arity(fname, args, 1, 1)) return {};
        items(self).push_back(std::move(a[0]));
        return {};
      case name::insert: {
        if (!check_arity(fname, args, 2, 2)) return {};
        auto i = as_index(a[0]);
        if (!i) return {};
        auto const size = static_cast<std::int64_t>(items(self).size());
        if (*i < 0) *i = std::max<std::int64_t>(*i + size, 0);
        items(self).insert(items(self).begin() + (std::min)(*i, size), std::move(a[1]));
        return {};
      }
      case name::extend: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto xs = collect(a[0]);
        if (!xs) return {};
        items(self).insert(items(self).end(), xs->begin(), xs->end());
        return {};
      }
      case name::pop: {
        if (!check_arity(fname, args, 0, 1)) return {};
        if (items(self).empty()) return raise(name::IndexError, "pop from empty list");
        value const index = a.empty() ? value::integer(-1) : a[0];
        auto const i = sequence_index(self, index, items(self).size(), "pop index out of range");
        if (!i) return {};
        value v = std::move(items(self)[*i]);
        items(self).erase(items(self).begin() + static_cast<std::ptrdiff_t>(*i));
        return v;
      }
      case name::remove:
      case name::index:
      case name::count: {
        if (!check_arity(fname, args, 1, 1)) return {};
        std::int64_t found = 0;
        for (std::size_t i = 0; i != items(self).size(); ++i) {
          if (!equals(items(self)[i], a[0])) continue;
          if (n == name::remove) {
            items(self).erase(items(self).begin() + static_cast<std::ptrdiff_t>(i));
            return {};
          }
          if (n == name::index) return value::integer(static_cast<std::int64_t>(i));
          ++found;
        }
        if (n == name::count) return value::integer(found);
        if (n == name::remove) return raise(name::ValueError, "list.remove(x): x not in list");
        return raise(name::ValueError, type_name(self) + ".index(x): x not in " + type_name(self));
      }
      case name::clear:
        if (!check_arity(fname, args, 0, 0)) return {};
        items(self).clear();
        return {};
      case name::copy:
        if (!check_arity(fname, args, 0, 0)) return {};
        return new_list(items(self));
      case name::reverse:
        if (!check_arity(fname, args, 0, 0)) return {};
        items(self) = std::vector<value>(items(self).rbegin(), items(self).rend());
        return {};
      case name::sort: {
        value const key = take_keyword(args, name::key).value_or(value{});
        value const reverse = take_keyword(args, name::reverse).value_or(value::boolean(false));
        if (!check_arity(fname, args, 0, 0)) return {};
        std::vector<value> xs = items(self);
        sort_values(xs, key, truthy(reverse));
        if (failed()) return {};
        items(self) = std::move(xs);
        return {};
      }
      default:
        return {};
    }
  }

  constexpr value file_method(name const n, arguments& args)
  {
    std::string_view const fname = spelling(n);
    if (!check_optional_argument(fname, "TextIOWrapper." + std::string(fname), args)) return {};
    auto const& a = args.positional;
    if (n == name::readline) {
      auto const limit = a.empty() ? std::optional<std::int64_t>(-1) : as_index(a[0]);
      if (!limit) return {};
      return new_str(read_line(*limit));
    }
    // read's size and readlines' hint may also be None
    std::int64_t limit = -1;
    if (!a.empty() && a[0].tag != type_tag::none) {
      if (!a[0].is_int()) return type_error("argument should be integer or None, not '" + type_name(a[0]) + "'");
      limit = a[0].i;
    }
    if (n == name::read) return new_str(read_input(limit));
    std::vector<value> lines;
    std::int64_t total = 0;
    while (true) {
      std::string line = read_line(-1);
      if (line.empty()) break;
      total += static_cast<std::int64_t>(line.size());
      lines.push_back(new_str(std::move(line)));
      if (limit > 0 && total > limit) break;
    }
    return new_list(std::move(lines));
  }

  constexpr value str_method(std::string const& s, name const n, std::string const& fname, arguments& args)
  {
    auto& a = args.positional;
    auto const string_arg = [&](std::size_t const i) -> std::optional<std::string> {
      if (a[i].tag == type_tag::str) return text(a[i]);
      type_error("must be str, not " + type_name(a[i]));
      return std::nullopt;
    };
    switch (n) {
      case name::join: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto xs = collect(a[0]);
        if (!xs) return {};
        std::string r;
        for (std::size_t i = 0; i != xs->size(); ++i) {
          if ((*xs)[i].tag != type_tag::str) {
            return type_error("sequence item " + to_decimal(static_cast<std::int64_t>(i)) + ": expected str instance, " + type_name((*xs)[i]) + " found");
          }
          if (i != 0) r += s;
          r += text((*xs)[i]);
        }
        return new_str(std::move(r));
      }
      case name::split: {
        if (!check_arity(fname, args, 0, 2)) return {};
        std::int64_t maxsplit = -1;
        if (a.size() == 2) {
          auto const m = as_index(a[1]);
          if (!m) return {};
          maxsplit = *m;
        }
        std::vector<value> parts;
        if (a.empty() || a[0].tag == type_tag::none) {
          std::size_t i = 0;
          while (true) {
            while (i < s.size() && is_space(s[i])) ++i;
            if (i == s.size()) break;
            if (maxsplit >= 0 && static_cast<std::int64_t>(parts.size()) == maxsplit) {
              std::size_t end = s.size();
              while (end > i && is_space(s[end - 1])) --end;
              parts.push_back(new_str(s.substr(i, end - i)));
              break;
            }
            std::size_t j = i;
            while (j < s.size() && !is_space(s[j])) ++j;
            parts.push_back(new_str(s.substr(i, j - i)));
            i = j;
          }
        } else {
          auto const sep = string_arg(0);
          if (!sep) return {};
          if (sep->empty()) return raise(name::ValueError, "empty separator");
          std::size_t i = 0;
          while (true) {
            std::size_t const j = maxsplit >= 0 && static_cast<std::int64_t>(parts.size()) == maxsplit ? std::string::npos : s.find(*sep, i);
            if (j == std::string::npos) {
              parts.push_back(new_str(s.substr(i)));
              break;
            }
            parts.push_back(new_str(s.substr(i, j - i)));
            i = j + sep->size();
          }
        }
        return new_list(std::move(parts));
      }
      case name::strip:
      case name::lstrip:
      case name::rstrip: {
        if (!check_arity(fname, args, 0, 1)) return {};
        std::optional<std::string> chars;
        if (!a.empty() && a[0].tag != type_tag::none) {
          chars = string_arg(0);
          if (!chars) return {};
        }
        auto const strippable = [&](char const c) { return chars ? chars->find(c) != std::string::npos : is_space(c); };
        std::size_t begin = 0;
        std::size_t end = s.size();
        if (n != name::rstrip) {
          while (begin < end && strippable(s[begin])) ++begin;
        }
        if (n != name::lstrip) {
          while (end > begin && strippable(s[end - 1])) --end;
        }
        return new_str(s.substr(begin, end - begin));
      }
      case name::upper:
      case name::lower: {
        if (!check_arity(fname, args, 0, 0)) return {};
        std::string r = s;
        for (char& c : r) c = n == name::upper ? to_upper(c) : to_lower(c);
        return new_str(std::move(r));
      }
      case name::replace: {
        if (!check_arity(fname, args, 2, 3)) return {};
        auto const from = string_arg(0);
        auto const to = string_arg(1);
        if (!from || !to) return {};
        std::int64_t limit = -1;
        if (a.size() == 3) {
          auto const l = as_index(a[2]);
          if (!l) return {};
          limit = *l;
        }
        std::string r;
        std::size_t i = 0;
        for (std::int64_t done = 0; limit < 0 || done < limit; ++done) {
          if (from->empty()) {
            // an empty pattern matches between every character
            if (i > s.size()) break;
            r += *to;
            if (i < s.size()) r += s[i];
            ++i;
            continue;
          }
          std::size_t const j = s.find(*from, i);
          if (j == std::string::npos) break;
          r += s.substr(i, j - i) + *to;
          i = j + from->size();
        }
        if (i < s.size()) r += s.substr(i);
        return new_str(std::move(r));
      }
      case name::startswith:
      case name::endswith: {
        if (!check_arity(fname, args, 1, 1)) return {};
        std::vector<value> candidates;
        if (a[0].tag == type_tag::tuple) {
          candidates = heap_[a[0].ref].items;
        } else {
          candidates.push_back(a[0]);
        }
        for (auto const& c : candidates) {
          if (c.tag != type_tag::str) {
            return type_error(symbol_name(symbol_of(n)) + " first arg must be str or a tuple of str, not " + type_name(c));
          }
          if (n == name::startswith ? s.starts_with(text(c)) : s.ends_with(text(c))) return value::boolean(true);
        }
        return value::boolean(false);
      }
      case name::find:
      case name::index:
      case name::count: {
        if (!check_arity(fname, args, 1, 1)) return {};
        auto const sub = string_arg(0);
        if (!sub) return {};
        if (n == name::count) {
          if (sub->empty()) return value::integer(static_cast<std::int64_t>(s.size() + 1));
          std::int64_t found = 0;
          for (std::size_t i = s.find(*sub); i != std::string::npos; i = s.find(*sub, i + sub->size())) ++found;
          return value::integer(found);
        }
        std::size_t const i = s.find(*sub);
        if (i == std::string::npos) return n == name::find ? value::integer(-1) : raise(name::ValueError, "substring not found");
        return value::integer(static_cast<std::int64_t>(i));
      }
      case name::isdigit:
      case name::isalpha:
      case name::isspace: {
        if (!check_arity(fname, args, 0, 0)) return {};
        if (s.empty()) return value::boolean(false);
        for (char const c : s) {
          bool const ok = n == name::isdigit ? is_digit(c) : n == name::isalpha ? is_alpha(c) : is_space(c);
          if (!ok) return value::boolean(false);
        }
        return value::boolean(true);
      }
      default:
        return {};
    }
  }

  constexpr value dict_method(value const& self, name const n, std::string const& fname, arguments& args)
  {
    auto& a = args.positional;
    switch (n) {
      case name::get:
      case name::setdefault: {
        if (!check_arity(fname, args, 1, 2)) return {};
        if (!check_hashable(a[0])) return {};
        if (auto const i = find_key(self.ref, a[0])) return heap_[self.ref].values[*i];
        value fallback = a.size() == 2 ? a[1] : value{};
        if (n == name::setdefault) dict_set(self.ref, a[0], fallback);
        return fallback;
      }
      case name::pop: {
        if (!check_arity(fname, args, 1, 2)) return {};
        if (!check_hashable(a[0])) return {};
        if (auto const i = find_key(self.ref, a[0])) {
          value v = heap_[self.ref].values[*i];
          heap_[self.ref].items.erase(heap_[self.ref].items.begin() + static_cast<std::ptrdiff_t>(*i));
          heap_[self.ref].values.erase(heap_[self.ref].values.begin() + static_cast<std::ptrdiff_t>(*i));
          return v;
        }
        if (a.size() == 2) return a[1];
        return raise_value(make_exception(name::KeyError, {a[0]}));
      }
      case name::keys:
      case name::values:
        if (!check_arity(fname, args, 0, 0)) return {};
        return new_list(n == name::keys ? heap_[self.ref].items : heap_[self.ref].values);
      case name::items: {
        if (!check_arity(fname, args, 0, 0)) return {};
        std::vector<value> pairs;
        for (std::size_t i = 0; i != heap_[self.ref].items.size(); ++i) {
          value k = heap_[self.ref].items[i];
          value v = heap_[self.ref].values[i];
          pairs.push_back(new_tuple({std::move(k), std::move(v)}));
        }
        return new_list(std::move(pairs));
      }
      case name::update: {
        auto keyword_args = std::move(args.keywords);
        args.keywords.clear();
        if (!check_arity(fname, args, 0, 1)) return {};
        if (!a.empty() && !update_dict(self, a[0])) return {};
        for (auto& [sym, v] : keyword_args) dict_set(self.ref, new_str(symbol_name(sym)), std::move(v));
        return {};
      }
      case name::clear:
        if (!check_arity(fname, args, 0, 0)) return {};
        heap_[self.ref].items.clear();
        heap_[self.ref].values.clear();
        return {};
      case name::copy: {
        if (!check_arity(fname, args, 0, 0)) return {};
        object o;
        o.items = heap_[self.ref].items;
        o.values = heap_[self.ref].values;
        return new_object(type_tag::dict, std::move(o));
      }
      default:
        return {};
    }
  }

  // Checks the arguments of a method taking none or exactly one, positional-only
  constexpr bool check_method_arity(std::string_view const fname, arguments const& args, std::size_t const n)
  {
    if (!args.keywords.empty()) {
      type_error(std::string(fname) + "() takes no keyword arguments");
      return false;
    }
    if (args.positional.size() == n) return true;
    type_error(
        std::string(fname) + (n == 0 ? "() takes no arguments (" : "() takes exactly one argument (")
        + to_decimal(static_cast<std::int64_t>(args.positional.size())) + " given)"
    );
    return false;
  }

  constexpr value set_method(value const& self, name const n, std::string const& fname, arguments& args)
  {
    auto& a = args.positional;
    switch (n) {
      case name::add:
      case name::remove:
      case name::discard: {
        if (!check_method_arity(fname, args, 1) || !check_hashable(a[0], "set element")) return {};
        auto const i = find_key(self.ref, a[0]);
        if (n == name::add) {
          if (!i) items(self).push_back(a[0]);
        } else if (i) {
          items(self).erase(items(self).begin() + static_cast<std::ptrdiff_t>(*i));
        } else if (n == name::remove) {
          return raise_value(make_exception(name::KeyError, {a[0]}));
        }
        return {};
      }
      case name::pop: {
        if (!check_method_arity(fname, args, 0)) return {};
        if (items(self).empty()) return raise_value(make_exception(name::KeyError, {new_str("pop from an empty set")}));
        value v = items(self).front();
        items(self).erase(items(self).begin());
        return v;
      }
      case name::clear:
        if (!check_method_arity(fname, args, 0)) return {};
        items(self).clear();
        return {};
      case name::copy:
        if (!check_method_arity(fname, args, 0)) return {};
        return new_set(items(self));
      case name::issubset:
      case name::issuperset:
      case name::isdisjoint: {
        if (!check_method_arity(fname, args, 1)) return {};
        if (n == name::issubset) {
          std::vector<value> const elements = items(self);
          auto const common = set_intersection(elements, a[0]);
          if (!common) return {};
          return value::boolean(common->size() == elements.size());
        }
        // both stop at the first element that decides the answer
        iteration it;
        if (!begin_iteration(a[0], it)) return {};
        value y;
        while (next(it, y)) {
          if (!check_hashable(y, "set element")) return {};
          if (find_key(self.ref, y).has_value() == (n == name::isdisjoint)) return value::boolean(false);
        }
        return value::boolean(true);
      }
      case name::symmetric_difference:
      case name::symmetric_difference_update: {
        if (!check_method_arity(fname, args, 1)) return {};
        auto const other = set_elements(a[0]);
        if (!other) return {};
        value const b = new_set(*other);
        auto r = set_binary(binary_op::bitxor, self, b);
        if (n == name::symmetric_difference) return new_set(std::move(r));
        items(self) = std::move(r);
        return {};
      }
      default:
        break;
    }

    // the methods taking any number of iterables
    if (!args.keywords.empty()) return type_error(fname + "() takes no keyword arguments");
    if (n == name::update || n == name::difference_update) {
      // each element changes the set as it is read, so an exception keeps the changes before it
      for (auto const& other : a) {
        bool const ok = for_each_set_element(other, [&](value const& y) {
          auto const i = find_key(self.ref, y);
          if (n == name::update && !i) items(self).push_back(y);
          if (n == name::difference_update && i) items(self).erase(items(self).begin() + static_cast<std::ptrdiff_t>(*i));
        });
        if (!ok) return {};
      }
      return {};
    }
    std::vector<value> r = items(self);
    for (auto const& other : a) {
      if (n == name::intersection || n == name::intersection_update) {
        auto common = set_intersection(r, other);
        if (!common) return {};
        r = std::move(*common);
        continue;
      }
      auto const ys = set_elements(other);
      if (!ys) return {};
      for (auto const& y : *ys) {
        if (n == name::union_) {
          set_add(r, y);
        } else {
          for (std::size_t i = 0; i != r.size(); ++i) {
            if (equals(r[i], y)) {
              r.erase(r.begin() + static_cast<std::ptrdiff_t>(i));
              break;
            }
          }
        }
      }
    }
    if (n != name::intersection_update) return new_set(std::move(r));
    items(self) = std::move(r);
    return {};
  }

  // --- expressions ---

  constexpr std::optional<std::vector<value>> eval_items(std::vector<node_id> const& ids, std::uint32_t const s)
  {
    std::vector<value> xs;
    for (node_id const id : ids) {
      if (m_.exprs[id].kind == expr_kind::starred) {
        value const v = eval(m_.exprs[id].a, s);
        if (failed()) return std::nullopt;
        auto ys = collect(v);
        if (!ys) return std::nullopt;
        xs.insert(xs.end(), ys->begin(), ys->end());
      } else {
        xs.push_back(eval(id, s));
        if (failed()) return std::nullopt;
      }
    }
    return xs;
  }

  // Runs the comprehension clause at index c and those after it, adding the elements to keys, and a dict comprehension's values to vals
  constexpr void comprehension_loop(expr const& e, std::uint32_t const c, std::uint32_t const s, std::vector<value>& keys, std::vector<value>& vals)
  {
    comprehension const& clause = m_.comprehensions[c];
    value const iterable = eval(clause.iter, s);
    if (failed()) return;
    iteration it;
    if (!begin_iteration(iterable, it)) return;
    value x;
    while (next(it, x)) {
      assign_target(clause.target, x, s);
      if (failed()) return;
      bool selected = true;
      for (node_id const cond : clause.conditions) {
        value const v = eval(cond, s);
        if (failed()) return;
        if (!truthy(v)) {
          selected = false;
          break;
        }
      }
      if (!selected) continue;
      if (clause.next != static_cast<std::uint32_t>(-1)) {
        comprehension_loop(e, clause.next, s, keys, vals);
        if (failed()) return;
        continue;
      }
      keys.push_back(eval(e.a, s));
      if (failed()) return;
      if (e.kind == expr_kind::set_comp && !check_hashable(keys.back(), "set element")) return;
      if (e.kind == expr_kind::dict_comp) {
        if (!check_hashable(keys.back())) return;
        vals.push_back(eval(e.b, s));
        if (failed()) return;
      }
    }
  }

  constexpr value eval_comprehension(expr const& e, std::uint32_t const s)
  {
    std::uint32_t const cs = new_scope(s, no_function);
    std::vector<value> keys;
    std::vector<value> vals;
    comprehension_loop(e, e.comprehension, cs, keys, vals);
    release_scope(cs);
    if (failed()) return {};
    if (e.kind == expr_kind::list_comp) return new_list(std::move(keys));
    if (e.kind == expr_kind::set_comp) {
      std::vector<value> elements;
      for (auto& x : keys) set_add(elements, std::move(x));
      return new_set(std::move(elements));
    }
    value d = new_dict();
    for (std::size_t i = 0; i != keys.size(); ++i) dict_set(d.ref, std::move(keys[i]), std::move(vals[i]));
    return d;
  }

  constexpr value eval_fstring(expr const& e, std::uint32_t const s)
  {
    std::string r;
    for (node_id const id : e.items) {
      expr const& part = m_.exprs[id];
      if (part.kind == expr_kind::string) {
        r += part.text;
        continue;
      }
      value v = eval(part.a, s);
      if (failed()) return {};
      if (part.conversion == 'r') v = new_str(repr(v));
      if (part.conversion == 's') v = new_str(str(v));
      std::string spec;
      if (part.b != no_node) {
        value const sv = eval_fstring(m_.exprs[part.b], s);
        if (failed()) return {};
        spec = text(sv);
      }
      r += format(v, spec);
      if (failed()) return {};
    }
    return new_str(std::move(r));
  }

  constexpr value eval(node_id const id, std::uint32_t const s)
  {
    expr const& e = m_.exprs[id];
    switch (e.kind) {
      case expr_kind::name:
        return lookup(e.sym, s);
      case expr_kind::integer:
        return value::integer(e.integer);
      case expr_kind::floating:
        return float_unsupported();
      case expr_kind::string:
        return literal(id, e.text);
      case expr_kind::none:
        return {};
      case expr_kind::true_:
        return value::boolean(true);
      case expr_kind::false_:
        return value::boolean(false);
      case expr_kind::fstring:
        return eval_fstring(e, s);
      case expr_kind::list:
      case expr_kind::tuple: {
        auto xs = eval_items(e.items, s);
        if (!xs) return {};
        return e.kind == expr_kind::list ? new_list(std::move(*xs)) : new_tuple(std::move(*xs));
      }
      case expr_kind::dict: {
        value d = new_dict();
        for (std::size_t i = 0; i != e.items.size(); ++i) {
          value k = eval(e.items[i], s);
          if (failed() || !check_hashable(k)) return {};
          value v = eval(e.items2[i], s);
          if (failed()) return {};
          dict_set(d.ref, std::move(k), std::move(v));
        }
        return d;
      }
      case expr_kind::set: {
        // as CPython does, evaluates the elements before the first unpacking and then adds them, and
        // adds each later element as soon as it is evaluated
        std::size_t first_starred = 0;
        while (first_starred != e.items.size() && m_.exprs[e.items[first_starred]].kind != expr_kind::starred) ++first_starred;
        std::vector<value> head;
        for (std::size_t i = 0; i != first_starred; ++i) {
          head.push_back(eval(e.items[i], s));
          if (failed()) return {};
        }
        std::vector<value> elements;
        auto const add = [&](value const& x) {
          if (!check_hashable(x, "set element")) return false;
          set_add(elements, x);
          return true;
        };
        for (auto const& x : head) {
          if (!add(x)) return {};
        }
        for (std::size_t i = first_starred; i != e.items.size(); ++i) {
          expr const& item = m_.exprs[e.items[i]];
          bool const starred = item.kind == expr_kind::starred;
          value const x = eval(starred ? item.a : e.items[i], s);
          if (failed()) return {};
          if (starred ? !for_each_set_element(x, [&](value const& y) { set_add(elements, y); }) : !add(x)) return {};
        }
        return new_set(std::move(elements));
      }
      case expr_kind::unary: {
        value const a = eval(e.a, s);
        if (failed()) return {};
        return unary(e.unary, a);
      }
      case expr_kind::binary: {
        value const a = eval(e.a, s);
        if (failed()) return {};
        value const b = eval(e.b, s);
        if (failed()) return {};
        return binary(e.binary, a, b);
      }
      case expr_kind::compare: {
        value left = eval(e.items[0], s);
        if (failed()) return {};
        for (std::size_t i = 0; i != e.compares.size(); ++i) {
          value right = eval(e.items[i + 1], s);
          if (failed()) return {};
          bool const holds = compare(e.compares[i], left, right);
          if (failed()) return {};
          if (!holds) return value::boolean(false);
          left = std::move(right);
        }
        return value::boolean(true);
      }
      case expr_kind::and_:
      case expr_kind::or_: {
        value v;
        for (node_id const item : e.items) {
          v = eval(item, s);
          if (failed()) return {};
          if (truthy(v) == (e.kind == expr_kind::or_)) return v;
        }
        return v;
      }
      case expr_kind::not_: {
        value const v = eval(e.a, s);
        if (failed()) return {};
        return value::boolean(!truthy(v));
      }
      case expr_kind::conditional: {
        value const test = eval(e.b, s);
        if (failed()) return {};
        return eval(truthy(test) ? e.a : e.c, s);
      }
      case expr_kind::call: {
        expr const& callee = m_.exprs[e.a];
        value f;
        if (callee.kind == expr_kind::attribute) {
          value const self = eval(callee.a, s);
          if (failed()) return {};
          if (self.tag != type_tag::module) {
            // a method call, which needs no bound method object
            arguments args;
            if (!eval_arguments(e, s, args)) return {};
            return call_method(self, callee.sym, args);
          }
          f = attribute(self, callee.sym);
        } else {
          f = eval(e.a, s);
        }
        if (failed()) return {};
        arguments args;
        if (!eval_arguments(e, s, args)) return {};
        return call(f, std::move(args));
      }
      case expr_kind::attribute: {
        value const obj = eval(e.a, s);
        if (failed()) return {};
        return attribute(obj, e.sym);
      }
      case expr_kind::subscript: {
        value const obj = eval(e.a, s);
        if (failed()) return {};
        if (m_.exprs[e.b].kind == expr_kind::slice) return get_slice(obj, m_.exprs[e.b], s);
        value const index = eval(e.b, s);
        if (failed()) return {};
        return get_item(obj, index);
      }
      case expr_kind::lambda:
        return make_function(e.function, s);
      case expr_kind::list_comp:
      case expr_kind::set_comp:
      case expr_kind::dict_comp:
        return eval_comprehension(e, s);
      case expr_kind::starred:
        return type_error("can't use starred expression here");
      case expr_kind::slice:
        return type_error("slices are only supported as a whole subscript");
      case expr_kind::formatted:
        return {};
    }
    return {};
  }

  // --- statements ---

  constexpr flow exec_block(std::vector<node_id> const& body, std::uint32_t const s)
  {
    for (node_id const id : body) {
      flow const f = exec(id, s);
      if (f != flow::normal) return f;
    }
    return flow::normal;
  }

  constexpr flow exec_loop_body(std::vector<node_id> const& body, std::uint32_t const s, bool& broke)
  {
    flow const f = exec_block(body, s);
    if (f == flow::break_) broke = true;
    return f == flow::break_ || f == flow::continue_ ? flow::normal : f;
  }

  constexpr bool matches(value const& exception, value const& cls)
  {
    if (cls.tag == type_tag::tuple) {
      for (auto const& c : std::vector<value>(heap_[cls.ref].items)) {
        if (matches(exception, c)) return true;
        if (failed()) return false;
      }
      return false;
    }
    if (cls.tag != type_tag::builtin || !is_exception_class(cls.builtin_name())) {
      type_error("catching classes that do not inherit from BaseException is not allowed");
      return false;
    }
    return is_subclass(exception.builtin_name(), cls.builtin_name());
  }

  constexpr flow exec_try(stmt const& st, std::uint32_t const s)
  {
    flow f = exec_block(st.body, s);
    if (f == flow::raise) {
      pending caught = std::move(*exc_);
      exc_.reset();
      bool handled = false;
      for (std::uint32_t const h : st.handlers) {
        handler const& hd = m_.handlers[h];
        if (hd.type != no_node) {
          value const cls = eval(hd.type, s);
          if (failed()) break;
          bool const match = matches(caught.exception, cls);
          if (failed()) break;
          if (!match) continue;
        }
        handled = true;
        if (hd.as != no_symbol) assign(hd.as, caught.exception, s);
        handling_.push_back(caught.exception);
        f = exec_block(hd.body, s);
        handling_.pop_back();
        break;
      }
      if (!handled && !failed()) {
        exc_ = std::move(caught);
        f = flow::raise;
      } else if (!handled) {
        f = flow::raise;
      }
    } else if (f == flow::normal) {
      f = exec_block(st.orelse, s);
    }
    if (st.finalbody.empty()) return f;
    // copying a disengaged optional<pending>, trivially copyable, reads its uninitialized value,
    // which Clang rejects in constant evaluation
    std::optional<pending> saved_exception;
    if (exc_) {
      saved_exception.emplace(*exc_);
      exc_.reset();
    }
    value saved_return = std::exchange(ret_, value{});
    flow const g = exec_block(st.finalbody, s);
    // a finally block that leaves by itself discards what the try was doing
    if (g != flow::normal) return g;
    if (saved_exception) exc_.emplace(*saved_exception);
    ret_ = std::move(saved_return);
    return f;
  }

  constexpr flow exec(node_id const id, std::uint32_t const s)
  {
    stmt const& st = m_.stmts[id];
    line_ = st.line;
    switch (st.kind) {
      case stmt_kind::expr:
        static_cast<void>(eval(st.a, s));
        return status();
      case stmt_kind::assign: {
        value const v = eval(st.a, s);
        for (node_id const t : st.targets) {
          if (failed()) break;
          assign_target(t, v, s);
        }
        return status();
      }
      case stmt_kind::aug_assign: {
        expr const& target = m_.exprs[st.targets[0]];
        auto const combine = [&](value const& current) -> value {
          value const rhs = eval(st.a, s);
          if (failed()) return {};
          // += and *= on a list change it in place, which every alias sees
          if (current.tag == type_tag::list && st.binary == binary_op::add) {
            auto xs = collect(rhs);
            if (!xs) return {};
            items(current).insert(items(current).end(), xs->begin(), xs->end());
            return current;
          }
          if (current.tag == type_tag::list && st.binary == binary_op::mul && rhs.is_int()) {
            value const repeated = repeat(current, rhs.i);
            items(current) = items(repeated);
            return current;
          }
          // |=, &=, -= and ^= change a set in place, and take only a set
          if (current.tag == type_tag::set && is_set_operator(st.binary)) {
            if (rhs.tag != type_tag::set) {
              return type_error("unsupported operand type(s) for " + std::string(operator_spelling(st.binary)) + "=: 'set' and '" + type_name(rhs) + "'");
            }
            items(current) = set_binary(st.binary, current, rhs);
            return current;
          }
          return binary(st.binary, current, rhs);
        };
        if (target.kind == expr_kind::name) {
          value const current = lookup(target.sym, s);
          if (failed()) return flow::raise;
          value v = combine(current);
          if (failed()) return flow::raise;
          assign(target.sym, std::move(v), s);
          return flow::normal;
        }
        if (target.kind == expr_kind::subscript && m_.exprs[target.b].kind != expr_kind::slice) {
          value const obj = eval(target.a, s);
          if (failed()) return flow::raise;
          value const index = eval(target.b, s);
          if (failed()) return flow::raise;
          value const current = get_item(obj, index);
          if (failed()) return flow::raise;
          value v = combine(current);
          if (failed()) return flow::raise;
          set_item(obj, index, std::move(v));
          return status();
        }
        raise(name::NotImplementedError, "this augmented assignment target is not supported by constpython");
        return flow::raise;
      }
      case stmt_kind::if_: {
        value const test = eval(st.a, s);
        if (failed()) return flow::raise;
        return exec_block(truthy(test) ? st.body : st.orelse, s);
      }
      case stmt_kind::while_: {
        bool broke = false;
        while (true) {
          value const test = eval(st.a, s);
          if (failed()) return flow::raise;
          if (!truthy(test)) break;
          flow const f = exec_loop_body(st.body, s, broke);
          if (f != flow::normal) return f;
          if (broke) return flow::normal;
        }
        return exec_block(st.orelse, s);
      }
      case stmt_kind::for_: {
        value const iterable = eval(st.a, s);
        if (failed()) return flow::raise;
        iteration it;
        if (!begin_iteration(iterable, it)) return flow::raise;
        bool broke = false;
        value x;
        while (next(it, x)) {
          assign_target(st.targets[0], x, s);
          if (failed()) return flow::raise;
          flow const f = exec_loop_body(st.body, s, broke);
          if (f != flow::normal) return f;
          if (broke) return flow::normal;
        }
        return exec_block(st.orelse, s);
      }
      case stmt_kind::break_:
        return flow::break_;
      case stmt_kind::continue_:
        return flow::continue_;
      case stmt_kind::pass:
      case stmt_kind::global:
      case stmt_kind::nonlocal:
        return flow::normal;
      case stmt_kind::return_:
        ret_ = st.a == no_node ? value{} : eval(st.a, s);
        return failed() ? flow::raise : flow::return_;
      case stmt_kind::def: {
        value f = make_function(st.function, s);
        if (failed()) return flow::raise;
        assign(m_.functions[st.function].sym, std::move(f), s);
        return flow::normal;
      }
      case stmt_kind::assert_: {
        value const test = eval(st.a, s);
        if (failed()) return flow::raise;
        if (truthy(test)) return flow::normal;
        std::vector<value> args;
        if (st.b != no_node) {
          args.push_back(eval(st.b, s));
          if (failed()) return flow::raise;
        }
        raise_value(make_exception(name::AssertionError, std::move(args)));
        return flow::raise;
      }
      case stmt_kind::del:
        for (node_id const t : st.targets) {
          delete_target(t, s);
          if (failed()) return flow::raise;
        }
        return flow::normal;
      case stmt_kind::raise: {
        if (st.a == no_node) {
          if (handling_.empty()) {
            raise(name::RuntimeError, "No active exception to reraise");
          } else {
            raise_value(handling_.back());
          }
          return flow::raise;
        }
        value v = eval(st.a, s);
        if (failed()) return flow::raise;
        if (v.tag == type_tag::builtin && is_exception_class(v.builtin_name())) v = make_exception(v.builtin_name(), {});
        if (v.tag != type_tag::exception) {
          type_error("exceptions must derive from BaseException");
          return flow::raise;
        }
        raise_value(std::move(v));
        return flow::raise;
      }
      case stmt_kind::try_:
        return exec_try(st, s);
      case stmt_kind::import_:
        for (auto const& alias : st.aliases) {
          value const m = import_module(alias.path);
          if (failed()) return flow::raise;
          assign(alias.as != no_symbol ? alias.as : alias.path.front(), m, s);
        }
        return flow::normal;
      case stmt_kind::import_from:
        return exec_import_from(st, s);
    }
    return flow::normal;
  }
};

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_INTERPRETER_HPP
