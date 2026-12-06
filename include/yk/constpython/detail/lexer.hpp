#ifndef YK_CONSTPYTHON_DETAIL_LEXER_HPP
#define YK_CONSTPYTHON_DETAIL_LEXER_HPP

#include <yk/constpython/detail/text.hpp>
#include <yk/constpython/error.hpp>

#include <cstddef>
#include <cstdint>
#include <expected>
#include <string>
#include <string_view>
#include <vector>

namespace yk::constpython::detail {

enum class token_kind : std::uint8_t { name, number, string, fstring, op, newline, indent, dedent, end };

struct token {
  token_kind kind = token_kind::end;
  std::string_view text;  // the spelling in the source; for a string, without prefix and quotes
  std::string value;      // a plain string's contents after escape processing
  int line = 0;
  bool raw = false;  // so the parser leaves the escapes in an f-string's text undecoded
};

inline constexpr std::string_view keywords[] = {
    "False",  "None",     "True", "and",    "as",      "assert", "async",  "await",  "break", "class",  "continue", "def",
    "del",    "elif",     "else", "except", "finally", "for",    "from",   "global", "if",    "import", "in",       "is",
    "lambda", "nonlocal", "not",  "or",     "pass",    "raise",  "return", "try",    "while", "with",   "yield",
};

[[nodiscard]] constexpr bool is_keyword(std::string_view const s) noexcept
{
  for (auto const k : keywords) {
    if (k == s) return true;
  }
  return false;
}

// Decodes the escape sequence whose backslash is at s[i], appending it to out; returns the index after it.
// An unrecognized escape keeps its backslash, as Python does.
[[nodiscard]] constexpr std::size_t decode_escape(std::string_view const s, std::size_t i, std::string& out)
{
  ++i;
  if (i == s.size()) {
    out += '\\';
    return i;
  }
  char const c = s[i++];
  switch (c) {
    case '\n':
      return i;
    case '\\':
      out += '\\';
      return i;
    case '\'':
      out += '\'';
      return i;
    case '"':
      out += '"';
      return i;
    case 'a':
      out += '\a';
      return i;
    case 'b':
      out += '\b';
      return i;
    case 'f':
      out += '\f';
      return i;
    case 'n':
      out += '\n';
      return i;
    case 'r':
      out += '\r';
      return i;
    case 't':
      out += '\t';
      return i;
    case 'v':
      out += '\v';
      return i;
    case 'x':
    case 'u':
    case 'U': {
      std::size_t const n = c == 'x' ? 2 : c == 'u' ? 4 : 8;
      std::uint32_t cp = 0;
      std::size_t j = i;
      for (; j != i + n && j < s.size() && digit_value(s[j]) < 16; ++j) cp = cp * 16 + static_cast<std::uint32_t>(digit_value(s[j]));
      if (j != i + n) break;
      append_utf8(out, cp);
      return j;
    }
    default:
      if ('0' <= c && c <= '7') {
        std::uint32_t cp = static_cast<std::uint32_t>(c - '0');
        for (std::size_t k = 0; k != 2 && i < s.size() && '0' <= s[i] && s[i] <= '7'; ++k) cp = cp * 8 + static_cast<std::uint32_t>(s[i++] - '0');
        append_utf8(out, cp);
        return i;
      }
      break;
  }
  out += '\\';
  out += c;
  return i;
}

inline constexpr std::string_view operators[] = {
    "**=", "//=", ">>=", "<<=", "...", "->", "**", "//", "==", "!=", "<=", ">=", "<<", ">>", "+=", "-=", "*=", "/=", "%=", "&=", "|=", "^=", "@=", ":=",
    "+",   "-",   "*",   "/",   "%",   "@",  "&",  "|",  "^",  "~",  "<",  ">",  "(",  ")",  "[",  "]",  "{",  "}",  ",",  ":",  ".",  ";",  "=",
};

// Splits a program into tokens, turning its indentation into indent and dedent tokens
[[nodiscard]] constexpr std::expected<std::vector<token>, error> tokenize(std::string_view const src)
{
  std::vector<token> toks;
  std::vector<int> indents{0};
  std::size_t pos = 0;
  int line = 1;
  int depth = 0;  // of open brackets, inside which newlines and indentation do not count
  bool line_start = true;

  auto const fail = [&](char const* type, std::string message) { return std::unexpected(error{type, std::move(message), line}); };
  auto const push = [&](token_kind const kind, std::string_view const text) { toks.push_back({kind, text, {}, line}); };

  while (true) {
    if (line_start && depth == 0) {
      int col = 0;
      while (pos < src.size() && (src[pos] == ' ' || src[pos] == '\t' || src[pos] == '\f')) {
        col = src[pos] == '\t' ? (col / 8 + 1) * 8 : src[pos] == ' ' ? col + 1 : 0;
        ++pos;
      }
      if (pos == src.size()) break;
      if (src[pos] == '\n' || src[pos] == '\r' || src[pos] == '#') {
        while (pos < src.size() && src[pos] != '\n') ++pos;
        if (pos < src.size()) {
          ++pos;
          ++line;
        }
        continue;
      }
      if (col > indents.back()) {
        if (toks.empty()) return fail("IndentationError", "unexpected indent");
        indents.push_back(col);
        push(token_kind::indent, {});
      } else {
        while (col < indents.back()) {
          indents.pop_back();
          push(token_kind::dedent, {});
        }
        if (col != indents.back()) return fail("IndentationError", "unindent does not match any outer indentation level");
      }
      line_start = false;
    }
    if (pos == src.size()) break;

    char const c = src[pos];
    if (c == ' ' || c == '\t' || c == '\f' || c == '\r') {
      ++pos;
      continue;
    }
    if (c == '#') {
      while (pos < src.size() && src[pos] != '\n') ++pos;
      continue;
    }
    if (c == '\n') {
      if (depth == 0) {
        push(token_kind::newline, {});
        line_start = true;
      }
      ++pos;
      ++line;
      continue;
    }
    if (c == '\\') {
      std::size_t next = pos + 1;
      if (next < src.size() && src[next] == '\r') ++next;
      if (next < src.size() && src[next] == '\n') {
        pos = next + 1;
        ++line;
        continue;
      }
      return fail("SyntaxError", "unexpected character after line continuation character");
    }

    std::size_t const start = pos;
    bool is_string = c == '\'' || c == '"';
    bool raw = false;
    bool formatted = false;
    if (is_identifier_start(c)) {
      while (pos < src.size() && is_identifier_char(src[pos])) ++pos;
      std::string_view const word = src.substr(start, pos - start);
      if (pos < src.size() && (src[pos] == '\'' || src[pos] == '"') && word.size() <= 2) {
        bool prefix = true;
        for (char const p : word) {
          char const l = to_lower(p);
          if (l == 'r' && !raw) {
            raw = true;
          } else if (l == 'f' && !formatted) {
            formatted = true;
          } else {
            prefix = false;
          }
        }
        if (prefix) {
          is_string = true;
        } else if (word.size() == 1 && (word[0] == 'b' || word[0] == 'B')) {
          return fail("SyntaxError", "bytes literals are not supported");
        }
      }
      if (!is_string) {
        push(token_kind::name, word);
        continue;
      }
    }

    if (is_string) {
      char const quote = src[pos];
      bool const triple = pos + 2 < src.size() && src[pos + 1] == quote && src[pos + 2] == quote;
      int const first_line = line;
      pos += triple ? 3 : 1;
      std::size_t const content = pos;
      std::string value;
      while (true) {
        if (pos >= src.size() || (!triple && src[pos] == '\n')) {
          line = first_line;
          return fail("SyntaxError", triple ? "unterminated triple-quoted string literal" : "unterminated string literal");
        }
        char const ch = src[pos];
        if (ch == quote && (!triple || (pos + 2 < src.size() && src[pos + 1] == quote && src[pos + 2] == quote))) break;
        if (ch == '\\' && pos + 1 < src.size()) {
          if (src[pos + 1] == '\n') ++line;
          if (raw || formatted) {
            value += src.substr(pos, 2);
            pos += 2;
          } else {
            pos = decode_escape(src, pos, value);
          }
          continue;
        }
        if (ch == '\n') ++line;
        value += ch;
        ++pos;
      }
      std::string_view const text = src.substr(content, pos - content);
      pos += triple ? 3 : 1;
      toks.push_back({formatted ? token_kind::fstring : token_kind::string, text, std::move(value), first_line, raw});
      continue;
    }

    if (is_digit(c) || (c == '.' && pos + 1 < src.size() && is_digit(src[pos + 1]))) {
      if (c == '0' && pos + 1 < src.size() && std::string_view("xXoObB").contains(src[pos + 1])) {
        pos += 2;
        while (pos < src.size() && (digit_value(src[pos]) < 36 || src[pos] == '_')) ++pos;
      } else {
        while (pos < src.size() && (is_digit(src[pos]) || src[pos] == '_')) ++pos;
        if (pos < src.size() && src[pos] == '.') {
          ++pos;
          while (pos < src.size() && (is_digit(src[pos]) || src[pos] == '_')) ++pos;
        }
        if (pos < src.size() && (src[pos] == 'e' || src[pos] == 'E')) {
          ++pos;
          if (pos < src.size() && (src[pos] == '+' || src[pos] == '-')) ++pos;
          while (pos < src.size() && is_digit(src[pos])) ++pos;
        }
        if (pos < src.size() && is_identifier_start(src[pos])) return fail("SyntaxError", "invalid decimal literal");
      }
      push(token_kind::number, src.substr(start, pos - start));
      continue;
    }

    bool matched = false;
    for (auto const op : operators) {
      if (src.substr(pos, op.size()) == op) {
        if (op == "(" || op == "[" || op == "{") ++depth;
        if ((op == ")" || op == "]" || op == "}") && depth > 0) --depth;
        push(token_kind::op, op);
        pos += op.size();
        matched = true;
        break;
      }
    }
    if (!matched) return fail("SyntaxError", std::string("invalid character '") + c + "'");
  }

  if (!toks.empty() && toks.back().kind != token_kind::newline && toks.back().kind != token_kind::dedent) push(token_kind::newline, {});
  while (indents.size() > 1) {
    indents.pop_back();
    push(token_kind::dedent, {});
  }
  push(token_kind::end, {});
  return toks;
}

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_LEXER_HPP
