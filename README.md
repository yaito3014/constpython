# constpython

constpython is a header-only C++ interpreter for a subset of Python whose every part is `constexpr`,
so a Python program in a string literal runs at compile time, and its output is a compile-time
constant.

```cpp
#include <yk/constpython.hpp>

using namespace yk::constpython::literals;

constexpr auto out = R"(
def fib(n):
    return n if n < 2 else fib(n - 1) + fib(n - 2)

print([fib(n) for n in range(10)])
)"_py;

static_assert(out == "[0, 1, 1, 2, 3, 5, 8, 13, 21, 34]\n");
```

An exception the program raises fails compilation, with the exception as the diagnostic:

```
error: static assertion failed: constpython: line 2: IndexError: list index out of range
```

The library needs C++23. The diagnostic carries the exception where the compiler supports
user-generated `static_assert` messages: C++26, and Clang in C++23 mode too. Otherwise it reports
only that the program raised. Tested with GCC 15 and Clang 23.

MSVC (toolsets 14.44 and 14.52) cannot run the interpreter: its constant evaluation rejects a local
initialized from a call that recurses into the same declaration, reporting a read of an
uninitialized symbol.

## API

- `run<"source">()` runs the program at compile time and returns what it printed as a
  `fixed_string<N>`, which converts to `std::string_view` and compares with strings.
  `"source"_py` is the same.
- `run<"source", "input">()` runs it with `input` as its standard input, which `input()` and
  `sys.stdin` read; without it, standard input is empty.
- `run<"source", options{.recursion_limit = ..., .capacity = ...}>()` changes the limits:
  `recursion_limit` (default 64) is the Python call depth that raises `RecursionError`, and
  `capacity` (default 64 KiB) is the most output a compile-time run can produce.
- `exec(source, options)` and `exec(source, input, options)` run a program at compile time or at
  run time and return a `result`: `output` holds what it printed (including before an exception),
  and `exception`, when set, holds the exception's `type`, `message` and `line`. A program behaves
  the same in both, limits included.

## Compiler limits

Interpreting takes far more constant-evaluation steps than the compilers allow by default, so
anything beyond small programs needs:

- Clang: `-fconstexpr-steps=1000000000`
- GCC: `-fconstexpr-ops-limit=4294967296 -fconstexpr-loop-limit=100000000`
- MSVC: `/constexpr:steps2147483647`

Each Python call nests several C++ calls, and the compilers bound constant evaluation's call depth
(512 by default). The default `recursion_limit` stays under that bound; to recurse deeper, raise
both it and `-fconstexpr-depth` (MSVC: `/constexpr:depth`).

## Supported Python

- Types: `None`, `bool`, `int` (64-bit; overflow raises `OverflowError`), `str`, `list`, `tuple`,
  `dict` and `set` (both insertion-ordered), `range`, functions, and builtin exceptions
- Statements: assignment (chained, tuple unpacking with `*rest`, subscript, augmented, annotated),
  `if`/`elif`/`else`, `while` and `for` (with `else`), `break`, `continue`, `pass`, `def`
  (defaults, keyword arguments, `*args`, `**kwargs`, keyword-only parameters), `return`, `global`,
  `nonlocal`, `del`, `assert`, `raise`, `try`/`except`/`else`/`finally`, `import` and `from ...
  import` (of `sys`)
- Expressions: arithmetic, bitwise and comparison operators (chained), `and`/`or`/`not`,
  conditional expressions, `lambda` and closures, indexing and slicing, list, dict and set
  comprehensions, generator expressions (evaluated as lists), f-strings with conversions and format
  specifications
- Builtins: `print`, `len`, `range`, `str`, `int`, `bool`, `list`, `tuple`, `dict`, `set`, `abs`,
  `min`, `max`, `sum`, `sorted`, `reversed`, `enumerate`, `zip`, `map`, `filter`, `any`, `all`,
  `repr`, `chr`, `ord`, `divmod`, `pow`, `hex`, `bin`, `oct`, `isinstance`, `format`, `input`
- Methods: the common ones of `list`, `str` and `dict`, and all of `set`'s
- Modules: `sys`, with `sys.stdin` and its `read`, `readline`, `readlines` and iteration over
  lines

## Differences from CPython

Output and exception messages follow CPython 3.15.

- Not supported: `float` (so `/` raises `NotImplementedError`), `frozenset`, classes, generators
  and `yield`, `with`, modules other than `sys` and attributes of `sys` other than `stdin`, `**`
  argument unpacking, the walrus operator `:=`, arbitrary-precision `int`
- A `set` keeps its elements in insertion order, where CPython's order follows their hashes:
  `{3, 1, 2}` prints as `{3, 1, 2}` rather than `{1, 2, 3}`, and `pop` removes the oldest element.
  Operators and methods keep the left operand's elements first, in its order.
- `reversed`, `enumerate`, `zip`, `map`, `filter`, and `dict.keys`/`values`/`items` return lists
  rather than iterators or views
- `str` is a sequence of bytes: `len` and indexing count UTF-8 code units
- The `repr` of a function or method has no address
