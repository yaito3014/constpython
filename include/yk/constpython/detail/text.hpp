#ifndef YK_CONSTPYTHON_DETAIL_TEXT_HPP
#define YK_CONSTPYTHON_DETAIL_TEXT_HPP

#include <cstdint>
#include <string>
#include <string_view>

namespace yk::constpython::detail {

[[nodiscard]] constexpr bool is_digit(char const c) noexcept { return '0' <= c && c <= '9'; }

[[nodiscard]] constexpr bool is_alpha(char const c) noexcept { return ('a' <= c && c <= 'z') || ('A' <= c && c <= 'Z'); }

[[nodiscard]] constexpr bool is_space(char const c) noexcept { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; }

[[nodiscard]] constexpr bool is_identifier_start(char const c) noexcept { return c == '_' || is_alpha(c); }

[[nodiscard]] constexpr bool is_identifier_char(char const c) noexcept { return is_identifier_start(c) || is_digit(c); }

[[nodiscard]] constexpr char to_upper(char const c) noexcept { return 'a' <= c && c <= 'z' ? static_cast<char>(c - 'a' + 'A') : c; }

[[nodiscard]] constexpr char to_lower(char const c) noexcept { return 'A' <= c && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }

// the value of c as a digit in bases up to 36, or 36 when it is not one
[[nodiscard]] constexpr int digit_value(char const c) noexcept
{
  if (is_digit(c)) return c - '0';
  if ('a' <= c && c <= 'z') return c - 'a' + 10;
  if ('A' <= c && c <= 'Z') return c - 'A' + 10;
  return 36;
}

// the digits of the magnitude of v in the given base, lowercase
[[nodiscard]] constexpr std::string magnitude_digits(std::int64_t const v, int const base)
{
  // negating through unsigned keeps INT64_MIN representable
  std::uint64_t u = v < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(v) : static_cast<std::uint64_t>(v);
  std::string digits;
  do {
    digits.insert(digits.begin(), "0123456789abcdefghijklmnopqrstuvwxyz"[u % static_cast<std::uint64_t>(base)]);
    u /= static_cast<std::uint64_t>(base);
  } while (u != 0);
  return digits;
}

constexpr void append_utf8(std::string& out, std::uint32_t const cp)
{
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xC0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xE0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  } else {
    out += static_cast<char>(0xF0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
    out += static_cast<char>(0x80 | (cp & 0x3F));
  }
}

[[nodiscard]] constexpr std::string to_decimal(std::int64_t const v) { return (v < 0 ? "-" : "") + magnitude_digits(v, 10); }

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_TEXT_HPP
