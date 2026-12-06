#include <yk/constpython/detail/checked.hpp>

#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <limits>
#include <optional>

namespace {

namespace detail = yk::constpython::detail;

constexpr auto max = std::numeric_limits<std::int64_t>::max();
constexpr auto min = std::numeric_limits<std::int64_t>::min();

// the result, or nullopt on overflow, also checking that overflow leaves out unchanged
template<auto Op>
constexpr std::optional<std::int64_t> apply(std::int64_t const a, std::int64_t const b)
{
  std::int64_t out = 42;
  if (Op(a, b, out)) return out == 42 ? std::nullopt : std::optional<std::int64_t>(-1);
  return out;
}

constexpr auto add = [](std::int64_t a, std::int64_t b, std::int64_t& out) { return detail::add_overflow(a, b, out); };
constexpr auto sub = [](std::int64_t a, std::int64_t b, std::int64_t& out) { return detail::sub_overflow(a, b, out); };
constexpr auto mul = [](std::int64_t a, std::int64_t b, std::int64_t& out) { return detail::mul_overflow(a, b, out); };

}  // namespace

TEST_CASE("add_overflow")
{
  STATIC_REQUIRE(apply<add>(2, 3) == 5);
  STATIC_REQUIRE(apply<add>(max, 0) == max);
  STATIC_REQUIRE(apply<add>(max - 1, 1) == max);
  STATIC_REQUIRE(apply<add>(min, max) == -1);
  STATIC_REQUIRE(apply<add>(min + 1, -1) == min);
  STATIC_REQUIRE(apply<add>(max, 1) == std::nullopt);
  STATIC_REQUIRE(apply<add>(min, -1) == std::nullopt);
  STATIC_REQUIRE(apply<add>(min, min) == std::nullopt);
}

TEST_CASE("sub_overflow")
{
  STATIC_REQUIRE(apply<sub>(2, 3) == -1);
  STATIC_REQUIRE(apply<sub>(-1, max) == min);
  STATIC_REQUIRE(apply<sub>(max, max) == 0);
  STATIC_REQUIRE(apply<sub>(0, max) == -max);
  STATIC_REQUIRE(apply<sub>(0, min) == std::nullopt);
  STATIC_REQUIRE(apply<sub>(min, 1) == std::nullopt);
  STATIC_REQUIRE(apply<sub>(max, -1) == std::nullopt);
  STATIC_REQUIRE(apply<sub>(-2, max) == std::nullopt);
}

TEST_CASE("mul_overflow")
{
  STATIC_REQUIRE(apply<mul>(6, -7) == -42);
  STATIC_REQUIRE(apply<mul>(0, min) == 0);
  STATIC_REQUIRE(apply<mul>(min, 0) == 0);
  STATIC_REQUIRE(apply<mul>(min, 1) == min);
  STATIC_REQUIRE(apply<mul>(-1, max) == -max);
  STATIC_REQUIRE(apply<mul>(std::int64_t{1} << 62, -2) == min);
  STATIC_REQUIRE(apply<mul>(-(std::int64_t{1} << 31), std::int64_t{1} << 32) == min);
  STATIC_REQUIRE(apply<mul>(3037000499, 3037000499) == 9223372030926249001);
  STATIC_REQUIRE(apply<mul>(min, -1) == std::nullopt);
  STATIC_REQUIRE(apply<mul>(-1, min) == std::nullopt);
  STATIC_REQUIRE(apply<mul>(std::int64_t{1} << 62, 2) == std::nullopt);
  STATIC_REQUIRE(apply<mul>(3037000500, 3037000500) == std::nullopt);
  STATIC_REQUIRE(apply<mul>(min, min) == std::nullopt);
}
