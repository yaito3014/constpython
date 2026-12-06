// The library compiles under the macros Windows headers define: <windows.h> defines min and max
// unless NOMINMAX is defined, and MSVC's <stdio.h> defines stdin as an expression. The standard
// headers come first, as they would in a program including <windows.h> after them.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <expected>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#define min(a, b) (((a) < (b)) ? (a) : (b))
#define max(a, b) (((a) > (b)) ? (a) : (b))
#undef stdin
#define stdin (windows_stdin())

#include <yk/constpython.hpp>

TEST_CASE("windows macros") { STATIC_REQUIRE(yk::constpython::run<"import sys\nprint(min(3, 1), max(3, 1), sys.stdin.read())", "x">() == "1 3 x\n"); }
