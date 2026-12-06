#ifndef YK_CONSTPYTHON_DETAIL_CHECKED_HPP
#define YK_CONSTPYTHON_DETAIL_CHECKED_HPP

#include <cstdint>
#include <limits>

namespace yk::constpython::detail {

// Each stores a op b in out and returns false, or returns true, leaving out unchanged, when the
// result does not fit in std::int64_t

[[nodiscard]] constexpr bool add_overflow(std::int64_t const a, std::int64_t const b, std::int64_t& out) noexcept
{
  constexpr auto max = (std::numeric_limits<std::int64_t>::max)();
  constexpr auto min = (std::numeric_limits<std::int64_t>::min)();
  if (b > 0 ? a > max - b : a < min - b) return true;
  out = a + b;
  return false;
}

[[nodiscard]] constexpr bool sub_overflow(std::int64_t const a, std::int64_t const b, std::int64_t& out) noexcept
{
  constexpr auto max = (std::numeric_limits<std::int64_t>::max)();
  constexpr auto min = (std::numeric_limits<std::int64_t>::min)();
  if (b < 0 ? a > max + b : a < min + b) return true;
  out = a - b;
  return false;
}

[[nodiscard]] constexpr bool mul_overflow(std::int64_t const a, std::int64_t const b, std::int64_t& out) noexcept
{
  auto const magnitude = [](std::int64_t const v) { return v < 0 ? std::uint64_t{0} - static_cast<std::uint64_t>(v) : static_cast<std::uint64_t>(v); };
  std::uint64_t const x = magnitude(a);
  std::uint64_t const y = magnitude(b);
  bool const negative = (a < 0) != (b < 0);
  std::uint64_t const limit = static_cast<std::uint64_t>((std::numeric_limits<std::int64_t>::max)()) + (negative ? 1 : 0);
  if (y != 0 && x > limit / y) return true;
  std::uint64_t const product = x * y;
  // conversion to a signed type is modular, so this is exact for -2^63 too
  out = static_cast<std::int64_t>(negative ? std::uint64_t{0} - product : product);
  return false;
}

}  // namespace yk::constpython::detail

#endif  // YK_CONSTPYTHON_DETAIL_CHECKED_HPP
