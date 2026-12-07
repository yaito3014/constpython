#include <yk/constpython.hpp>

#include <catch2/catch_test_macros.hpp>

#include <string_view>

namespace {

using yk::constpython::exec;
using yk::constpython::run;

// the exception type a program raises, or "" when it runs to completion
constexpr std::string exception_type(std::string_view src)
{
  auto const r = exec(src);
  return r.ok() ? std::string() : r.exception->type;
}

constexpr std::string exception_text(std::string_view src)
{
  auto const r = exec(src);
  return r.ok() ? std::string() : r.exception->what();
}

}  // namespace

TEST_CASE("print")
{
  STATIC_REQUIRE(run<"print(1)">() == "1\n");
  STATIC_REQUIRE(run<"print('hello', 'world')">() == "hello world\n");
  STATIC_REQUIRE(run<"print(1, 2, sep=', ', end='!')">() == "1, 2!");
  STATIC_REQUIRE(run<"print()">() == "\n");
  STATIC_REQUIRE(run<"print(None, True, False)">() == "None True False\n");
  STATIC_REQUIRE(run<"">() == "");
}

TEST_CASE("literal operator")
{
  using namespace yk::constpython::literals;
  STATIC_REQUIRE("print(6 * 7)"_py == "42\n");
}

TEST_CASE("integer arithmetic")
{
  STATIC_REQUIRE(run<"print(1 + 2 * 3 - 4)">() == "3\n");
  STATIC_REQUIRE(run<"print(7 // 2, -7 // 2, 7 % 3, -7 % 3, 7 % -3)">() == "3 -4 1 2 -2\n");
  STATIC_REQUIRE(run<"print(2 ** 10, -2 ** 2, (-2) ** 3)">() == "1024 -4 -8\n");
  STATIC_REQUIRE(run<"print(0x1f, 0o17, 0b101, 1_000)">() == "31 15 5 1000\n");
  STATIC_REQUIRE(run<"print(6 & 3, 6 | 3, 6 ^ 3, ~6, 1 << 4, 256 >> 2)">() == "2 7 5 -7 16 64\n");
  STATIC_REQUIRE(run<"print(True + True, -True)">() == "2 -1\n");
  STATIC_REQUIRE(exception_type("1 // 0") == "ZeroDivisionError");
  STATIC_REQUIRE(exception_type("1 % 0") == "ZeroDivisionError");
}

TEST_CASE("comparison and boolean operators")
{
  STATIC_REQUIRE(run<"print(1 < 2 < 3, 1 < 3 < 2, 1 if False else 2 != 3)">() == "True False True\n");
  STATIC_REQUIRE(run<"print(0 or 'x', 1 and 0, not [], None is None, 1 is not None)">() == "x 0 True True True\n");
  STATIC_REQUIRE(run<"print('a' < 'b', [1, 2] < [1, 3], (1, 2) == (1, 2))">() == "True True True\n");
  STATIC_REQUIRE(run<"print(2 in [1, 2], 'bc' in 'abcd', 3 not in (1, 2), 'k' in {'k': 1})">() == "True True True True\n");
  STATIC_REQUIRE(exception_type("1 < 'a'") == "TypeError");
}

TEST_CASE("strings")
{
  STATIC_REQUIRE(run<R"(print("ab" + 'cd', 'ab' * 3, len('hello')))">() == "abcd ababab 5\n");
  STATIC_REQUIRE(run<R"(print('a\tb\\n', r'a\tb'))">() == "a\tb\\n a\\tb\n");
  STATIC_REQUIRE(run<R"(print('hello'[1], 'hello'[-1], 'hello'[1:3], 'hello'[::-1]))">() == "e o el olleh\n");
  STATIC_REQUIRE(run<R"(print(repr('it\'s'), repr("a'b\"c"), repr('x\n')))">() == "\"it's\" 'a\\'b\"c' 'x\\n'\n");
  STATIC_REQUIRE(run<R"(print('-'.join(['a', 'b', 'c']), 'a b  c'.split(), 'a,b'.split(','), '  x '.strip()))">() == "a-b-c ['a', 'b', 'c'] ['a', 'b'] x\n");
  STATIC_REQUIRE(run<R"(print('Hi'.upper(), 'Hi'.lower(), 'aXa'.replace('a', 'bb'), 'abc'.startswith('ab'), 'abc'.find('c')))">() == "HI hi bbXbb True 2\n");
  STATIC_REQUIRE(run<"print('''two\nlines''')">() == "two\nlines\n");
  STATIC_REQUIRE(run<"print('con' 'cat')">() == "concat\n");
  STATIC_REQUIRE(exception_type("'abc'[3]") == "IndexError");
}

TEST_CASE("f-strings")
{
  STATIC_REQUIRE(run<"x = 3\nprint(f'{x} squared is {x * x}')">() == "3 squared is 9\n");
  STATIC_REQUIRE(run<"print(f'{{}} {\"q\"!r} {[1, 2]}')">() == "{} 'q' [1, 2]\n");
  STATIC_REQUIRE(
      run<"print(f'[{42:>5}] [{42:<5}] [{42:^6}] [{42:05}] [{255:x}] [{5:b}] [{\"ab\":*>4}]')">() == "[   42] [42   ] [  42  ] [00042] [ff] [101] [**ab]\n"
  );
  STATIC_REQUIRE(run<"w = 4\nprint(f'[{7:{w}}]')">() == "[   7]\n");
}

TEST_CASE("lists, tuples and dicts")
{
  STATIC_REQUIRE(run<"xs = [3, 1, 2]\nxs.append(0)\nprint(xs, len(xs), xs[0], xs[-1])">() == "[3, 1, 2, 0] 4 3 0\n");
  STATIC_REQUIRE(run<"xs = [3, 1, 2]\nxs.sort()\nprint(xs, sorted([3, 1, 2], reverse=True))">() == "[1, 2, 3] [3, 2, 1]\n");
  STATIC_REQUIRE(run<"xs = [1, 2, 3, 4, 5]\nprint(xs[1:4], xs[::2], xs[-2:])">() == "[2, 3, 4] [1, 3, 5] [4, 5]\n");
  STATIC_REQUIRE(run<"a = [1]\nb = a\nb.append(2)\nprint(a)">() == "[1, 2]\n");
  STATIC_REQUIRE(run<"xs = [1, 2, 3]\nxs[1] = 20\nxs[0] += 5\nprint(xs, xs.pop(), xs)">() == "[6, 20] 3 [6, 20]\n");
  STATIC_REQUIRE(run<"print((1,), (1, 2), (), tuple([1, 2]))">() == "(1,) (1, 2) () (1, 2)\n");
  STATIC_REQUIRE(run<"d = {'a': 1}\nd['b'] = 2\nd['a'] += 10\nprint(d, d['b'], d.get('c', 0), len(d))">() == "{'a': 11, 'b': 2} 2 0 2\n");
  STATIC_REQUIRE(run<"d = {1: 'x', 2: 'y'}\nprint(list(d.keys()), list(d.values()), list(d.items()))">() == "[1, 2] ['x', 'y'] [(1, 'x'), (2, 'y')]\n");
  STATIC_REQUIRE(run<"xs = [1]\nxs.append(xs)\nprint(xs)">() == "[1, [...]]\n");
  STATIC_REQUIRE(exception_type("{}['k']") == "KeyError");
  STATIC_REQUIRE(exception_type("{[]: 1}") == "TypeError");
  STATIC_REQUIRE(exception_type("[1][5]") == "IndexError");
}

TEST_CASE("assignment forms")
{
  STATIC_REQUIRE(run<"a, b = 1, 2\na, b = b, a\nprint(a, b)">() == "2 1\n");
  STATIC_REQUIRE(run<"a = b = 5\nprint(a, b)">() == "5 5\n");
  STATIC_REQUIRE(run<"(a, b), c = [1, 2], 3\nprint(a, b, c)">() == "1 2 3\n");
  STATIC_REQUIRE(run<"first, *rest = [1, 2, 3]\nprint(first, rest)">() == "1 [2, 3]\n");
  STATIC_REQUIRE(run<"x: int = 5\nx -= 2\nx *= 3\nprint(x)">() == "9\n");
  STATIC_REQUIRE(exception_type("a, b = [1, 2, 3]") == "ValueError");
}

TEST_CASE("control flow")
{
  STATIC_REQUIRE(run<R"(
x = 5
if x < 3:
    print('small')
elif x < 10:
    print('medium')
else:
    print('large')
)">() == "medium\n");
  STATIC_REQUIRE(run<R"(
total = 0
i = 0
while True:
    i += 1
    if i % 2 == 0:
        continue
    if i > 9:
        break
    total += i
print(total)
)">() == "25\n");
  STATIC_REQUIRE(run<R"(
for i in range(3):
    print(i, end=' ')
for c in 'ab':
    print(c, end=' ')
for k, v in [(1, 'x'), (2, 'y')]:
    print(k, v, end=' ')
)">() == "0 1 2 a b 1 x 2 y ");
  STATIC_REQUIRE(run<R"(
for n in range(2, 12):
    for d in range(2, n):
        if n % d == 0:
            break
    else:
        print(n, end=' ')
)">() == "2 3 5 7 11 ");
  STATIC_REQUIRE(run<"print(list(range(10, 0, -3)), 'yes' if 1 else 'no')">() == "[10, 7, 4, 1] yes\n");
  STATIC_REQUIRE(run<"if True: print('one'); print('line')">() == "one\nline\n");
}

TEST_CASE("functions")
{
  STATIC_REQUIRE(run<R"(
def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)
print(fib(15))
)">() == "610\n");
  STATIC_REQUIRE(run<R"(
def greet(name, greeting='Hello', *, punct='!'):
    return greeting + ', ' + name + punct
print(greet('Ann'), greet('Bob', 'Hi'), greet(greeting='Yo', name='Cy', punct='?'))
)">() == "Hello, Ann! Hi, Bob! Yo, Cy?\n");
  STATIC_REQUIRE(run<R"(
def total(*args):
    return sum(args)
print(total(1, 2, 3), total(*[4, 5]))
)">() == "6 9\n");
  STATIC_REQUIRE(run<R"(
def counter():
    n = 0
    def inc():
        nonlocal n
        n += 1
        return n
    return inc
c = counter()
c()
c()
print(c())
)">() == "3\n");
  STATIC_REQUIRE(run<R"(
g = 1
def set_g():
    global g
    g = 2
set_g()
print(g)
)">() == "2\n");
  STATIC_REQUIRE(run<"square = lambda x: x * x\nprint(square(7), (lambda: 'k')())">() == "49 k\n");
  STATIC_REQUIRE(run<"def f():\n    pass\nprint(f())">() == "None\n");
  STATIC_REQUIRE(exception_type("x = 1\ndef f():\n    print(x)\n    x = 2\nf()") == "UnboundLocalError");
  STATIC_REQUIRE(exception_type("def f(a):\n    pass\nf()") == "TypeError");
  STATIC_REQUIRE(exception_type("def f():\n    return f()\nf()") == "RecursionError");
}

TEST_CASE("sets")
{
  STATIC_REQUIRE(run<"print({1, 2, 2, 3}, set(), set('aba'), len({1, True}), bool(set()))">() == "{1, 2, 3} set() {'a', 'b'} 1 False\n");
  STATIC_REQUIRE(run<"print({3, 1, 2}, list({3, 1, 2}))">() == "{3, 1, 2} [3, 1, 2]\n");
  STATIC_REQUIRE(run<"print({x % 3 for x in range(10)}, {*[1, 2], *(2, 3)}, set({1: 'x', 2: 'y'}))">() == "{0, 1, 2} {1, 2, 3} {1, 2}\n");
  STATIC_REQUIRE(run<"print(2 in {1, 2}, 3 not in {1, 2}, {1, 2} == {2, 1}, {1} == [1], {1} in [{1}])">() == "True True True False True\n");
  STATIC_REQUIRE(run<"print({1, 2} | {2, 3}, {1, 2} & {2, 3}, {1, 2} - {2, 3}, {1, 2} ^ {2, 3})">() == "{1, 2, 3} {2} {1} {1, 3}\n");
  STATIC_REQUIRE(run<"print({1} < {1, 2}, {1} < {1}, {1} <= {1}, {1, 2} > {1}, {1} >= {2}, {1, 2} <= {3})">() == "True False True True False False\n");
  STATIC_REQUIRE(run<"s = {1}\nt = s\nt |= {2}\nt -= {1}\nprint(s, s is t)\nt = t | {3}\nprint(s)">() == "{2} True\n{2}\n");
  STATIC_REQUIRE(run<"s = {1, 2}\ns.add(3)\ns.discard(5)\ns.discard(1)\ns.remove(2)\ns.update([4], {5})\nprint(s)">() == "{3, 4, 5}\n");
  STATIC_REQUIRE(run<"s = {3, 1, 2}\nprint(s.pop(), s, s.copy() is s)\ns.clear()\nprint(s)">() == "3 {1, 2} False\nset()\n");
  STATIC_REQUIRE(
      run<"print({1, 2}.union([3], (4,)), {1, 2, 3}.intersection([2, 3], {3}), {1, 2, 3}.difference([1], [2]), {1, 2}.symmetric_difference([2, 3]))">()
      == "{1, 2, 3, 4} {3} {3} {1, 3}\n"
  );
  STATIC_REQUIRE(run<"print({1}.issubset([1, 2]), {1, 2}.issuperset([1]), {1}.isdisjoint([2]), {1}.isdisjoint({1}))">() == "True True True False\n");
  STATIC_REQUIRE(
      run<"s = {1, 2, 3}\ns.intersection_update([2, 3, 4])\nprint(s)\ns.difference_update([3])\nprint(s)\ns.symmetric_difference_update([2, 9])\nprint(s)">()
      == "{2, 3}\n{2}\n{9}\n"
  );
  STATIC_REQUIRE(run<"print(isinstance({1}, set), set, sorted({3, 1, 2}), f'{ {1} }')">() == "True <class 'set'> [1, 2, 3] {1}\n");
}

TEST_CASE("set errors")
{
  STATIC_REQUIRE(exception_text("{[1]}") == "line 1: TypeError: cannot use 'list' as a set element (unhashable type: 'list')");
  STATIC_REQUIRE(exception_text("{{1}}") == "line 1: TypeError: cannot use 'set' as a set element (unhashable type: 'set')");
  STATIC_REQUIRE(exception_text("[1] in {1}") == "line 1: TypeError: cannot use 'list' as a set element (unhashable type: 'list')");
  STATIC_REQUIRE(exception_text("{[1]: 2}") == "line 1: TypeError: cannot use 'list' as a dict key (unhashable type: 'list')");
  STATIC_REQUIRE(exception_text("{1}.remove(2)") == "line 1: KeyError: 2");
  STATIC_REQUIRE(exception_text("set().pop()") == "line 1: KeyError: 'pop from an empty set'");
  STATIC_REQUIRE(exception_text("{1} | [2]") == "line 1: TypeError: unsupported operand type(s) for |: 'set' and 'list'");
  STATIC_REQUIRE(exception_text("s = {1}\ns ^= [2]") == "line 2: TypeError: unsupported operand type(s) for ^=: 'set' and 'list'");
  STATIC_REQUIRE(exception_text("{1} < 3") == "line 1: TypeError: '<' not supported between instances of 'set' and 'int'");
  STATIC_REQUIRE(exception_text("{1}.union(3)") == "line 1: TypeError: 'int' object is not iterable");
  STATIC_REQUIRE(exception_text("{1}.add()") == "line 1: TypeError: set.add() takes exactly one argument (0 given)");
  STATIC_REQUIRE(exception_text("{1}.pop(0)") == "line 1: TypeError: set.pop() takes no arguments (1 given)");
  STATIC_REQUIRE(exception_text("{1}.union(x=1)") == "line 1: TypeError: set.union() takes no keyword arguments");
  STATIC_REQUIRE(exception_text("set([1], [2])") == "line 1: TypeError: set expected at most 1 argument, got 2");
  STATIC_REQUIRE(exception_text("set(x=1)") == "line 1: TypeError: set() takes no keyword arguments");
  STATIC_REQUIRE(exception_text("{1}[0]") == "line 1: TypeError: 'set' object is not subscriptable");
  // intersection and issubset hash plainly, and stop once every element is found
  STATIC_REQUIRE(exception_text("{1, 2}.intersection([1, [1]])") == "line 1: TypeError: unhashable type: 'list'");
  STATIC_REQUIRE(exception_text("{1, 2}.issubset([1, [1]])") == "line 1: TypeError: unhashable type: 'list'");
  STATIC_REQUIRE(exception_text("{1}.intersection([1, [1]])\n{1}.issubset([1, [1]])\n{1}.intersection_update([1, [1]])") == "");
  STATIC_REQUIRE(exception_text("{1}.isdisjoint([2, [1]])") == "line 1: TypeError: cannot use 'list' as a set element (unhashable type: 'list')");
  STATIC_REQUIRE(exception_text("{1}.isdisjoint([1, [1]])") == "");
  // updates keep what they did before raising
  STATIC_REQUIRE(run<"s = {1}\ntry:\n  s.update([2], [3, []])\nexcept TypeError:\n  print(s)">() == "{1, 2, 3}\n");
  STATIC_REQUIRE(run<"s = {1, 2, 3}\ntry:\n  s.difference_update([1], [2, []])\nexcept TypeError:\n  print(s)">() == "{3}\n");
  STATIC_REQUIRE(run<"s = {1, 2}\ns.difference_update(s)\nprint(s)">() == "set()\n");
  // a literal builds the elements before its first unpacking at once, and adds the rest one by one
  STATIC_REQUIRE(run<"try:\n  {[], *[print('later')]}\nexcept TypeError:\n  print('raised')">() == "raised\n");
  STATIC_REQUIRE(run<"try:\n  {[], print('first')}\nexcept TypeError:\n  print('raised')">() == "first\nraised\n");
  STATIC_REQUIRE(run<"try:\n  {1, *[print('a')], [], print('b')}\nexcept TypeError:\n  print('raised')">() == "a\nraised\n");
}

TEST_CASE("comprehensions")
{
  STATIC_REQUIRE(run<"print([x * x for x in range(5) if x % 2 == 0])">() == "[0, 4, 16]\n");
  STATIC_REQUIRE(run<"print([(x, y) for x in range(2) for y in 'ab'])">() == "[(0, 'a'), (0, 'b'), (1, 'a'), (1, 'b')]\n");
  STATIC_REQUIRE(run<"print({x: x * 2 for x in [1, 2]}, sum(x for x in range(4)))">() == "{1: 2, 2: 4} 6\n");
  STATIC_REQUIRE(run<"x = 'outer'\n[x for x in range(3)]\nprint(x)">() == "outer\n");
}

TEST_CASE("builtins")
{
  STATIC_REQUIRE(run<"print(abs(-3), min(3, 1, 2), max([4, 9, 2]), sum([1, 2, 3], 10))">() == "3 1 9 16\n");
  STATIC_REQUIRE(run<"print(int('42') + 1, int('-ff', 16), str(12) + 'x', bool(''), bool([0]))">() == "43 -255 12x False True\n");
  STATIC_REQUIRE(run<"print(list(enumerate('ab', 1)), list(zip([1, 2], 'xy')))">() == "[(1, 'a'), (2, 'b')] [(1, 'x'), (2, 'y')]\n");
  STATIC_REQUIRE(run<"print(list(map(lambda x: x + 1, [1, 2])), list(filter(None, [0, 1, 2])))">() == "[2, 3] [1, 2]\n");
  STATIC_REQUIRE(run<"print(any([0, 1]), all([1, 0]), chr(65), ord('a'), divmod(7, 2), hex(255), bin(5))">() == "True False A 97 (3, 1) 0xff 0b101\n");
  STATIC_REQUIRE(
      run<"print(sorted(['bb', 'a', 'ccc'], key=len), max('ab', 'c', key=len), list(reversed([1, 2, 3])))">() == "['a', 'bb', 'ccc'] ab [3, 2, 1]\n"
  );
  STATIC_REQUIRE(run<"print(isinstance(1, int), isinstance('s', (int, str)), isinstance(True, int), isinstance([], dict))">() == "True True True False\n");
  STATIC_REQUIRE(exception_type("int('x')") == "ValueError");
  STATIC_REQUIRE(exception_type("len(5)") == "TypeError");
}

TEST_CASE("exceptions")
{
  STATIC_REQUIRE(run<R"(
try:
    1 // 0
except ZeroDivisionError as e:
    print('caught', e)
)">() == "caught division by zero\n");
  STATIC_REQUIRE(run<R"(
def check(x):
    if x < 0:
        raise ValueError('negative')
    return x
try:
    check(-1)
except (TypeError, ValueError) as e:
    print(repr(e))
else:
    print('no error')
finally:
    print('done')
)">() == "ValueError('negative')\ndone\n");
  STATIC_REQUIRE(run<R"(
try:
    [][0]
except LookupError:
    print('lookup')
except Exception:
    print('other')
)">() == "lookup\n");
  STATIC_REQUIRE(run<R"(
def f():
    try:
        return 'try'
    finally:
        print('finally')
print(f())
)">() == "finally\ntry\n");
  STATIC_REQUIRE(
      run<"try:\n    raise KeyError('k')\nexcept KeyError:\n    try:\n        raise\n    except KeyError as e:\n        print(repr(e))">() == "KeyError('k')\n"
  );
  STATIC_REQUIRE(exception_type("assert 1 == 2, 'nope'") == "AssertionError");
  STATIC_REQUIRE(exception_text("print('partial')\nundefined_name") == "line 2: NameError: name 'undefined_name' is not defined");
}

TEST_CASE("syntax errors")
{
  STATIC_REQUIRE(exception_type("if True\n    pass") == "SyntaxError");
  STATIC_REQUIRE(exception_type("x = (1, 2") == "SyntaxError");
  STATIC_REQUIRE(exception_type("1 = x") == "SyntaxError");
  STATIC_REQUIRE(exception_type("'abc") == "SyntaxError");
  STATIC_REQUIRE(exception_type("if True:\n        a = 1\n    b = 2") == "IndentationError");
  STATIC_REQUIRE(exception_type("  x = 1") == "IndentationError");
  STATIC_REQUIRE(exception_type("class A: pass") == "SyntaxError");
  STATIC_REQUIRE(exception_type("def f():\n    from sys import *") == "SyntaxError");
  STATIC_REQUIRE(exception_type("from sys import") == "SyntaxError");
  STATIC_REQUIRE(exception_type("import sys as") == "SyntaxError");
  STATIC_REQUIRE(exception_text("from sys import stdin,") == "line 1: SyntaxError: trailing comma not allowed without surrounding parentheses");
}

TEST_CASE("output survives an exception")
{
  auto const r = exec("print('before')\nraise ValueError('bad')\nprint('after')");
  REQUIRE_FALSE(r.ok());
  REQUIRE(r.output == "before\n");
  REQUIRE(r.exception->type == "ValueError");
  REQUIRE(r.exception->message == "bad");
  REQUIRE(r.exception->line == 2);
}

TEST_CASE("a larger program")
{
  STATIC_REQUIRE(run<R"(
def sieve(n):
    is_prime = [True] * (n + 1)
    is_prime[0] = is_prime[1] = False
    for i in range(2, n + 1):
        if is_prime[i]:
            for j in range(i * i, n + 1, i):
                is_prime[j] = False
    return [i for i in range(n + 1) if is_prime[i]]

def word_counts(text):
    counts = {}
    for word in text.split():
        counts[word] = counts.get(word, 0) + 1
    return counts

primes = sieve(50)
print(f'{len(primes)} primes below 50, the largest is {primes[-1]}')
for word, n in sorted(word_counts('a b a c b a').items(), key=lambda kv: -kv[1]):
    print(word, n)
)">() == "15 primes below 50, the largest is 47\na 3\nb 2\nc 1\n");
}

TEST_CASE("options")
{
  using yk::constpython::options;
  constexpr std::string_view deep = "def f(n):\n    return 0 if n == 0 else 1 + f(n - 1)\nprint(f(20))";
  STATIC_REQUIRE(exec(deep).output == "20\n");
  STATIC_REQUIRE(exec(deep, {.recursion_limit = 10}).exception->type == "RecursionError");
  STATIC_REQUIRE(run<"print(1)", options{.recursion_limit = 10}>() == "1\n");
  STATIC_REQUIRE(run<"print('abc', end='')", options{.capacity = 3}>() == "abc");
}

// the output of a program reading input, or its exception
constexpr std::string with_input(std::string_view src, std::string_view input)
{
  auto const r = exec(src, input);
  return r.ok() ? r.output : r.exception->what();
}

TEST_CASE("input")
{
  STATIC_REQUIRE(with_input("a = input()\nb = input()\nprint(b, a)", "x\ny\n") == "y x\n");
  STATIC_REQUIRE(with_input("n = int(input('n? '))\nprint(n * 2)", "21\n") == "n? 42\n");
  STATIC_REQUIRE(with_input("print(repr(input()), repr(input()))", "\nlast") == "'' 'last'\n");
  STATIC_REQUIRE(with_input("print(repr(input()), repr(input()))", "a\r\nb\rc\n") == "'a\\r' 'b\\rc'\n");
  STATIC_REQUIRE(with_input("print(input(None))", "x") == "Nonex\n");
  STATIC_REQUIRE(with_input("xs = list(map(int, input().split()))\nprint(sum(xs))", "1 2 3\n") == "6\n");
  STATIC_REQUIRE(with_input("input()\ninput()", "x\n") == "line 2: EOFError: EOF when reading a line");
  STATIC_REQUIRE(with_input("input()", "") == "line 1: EOFError: EOF when reading a line");
  STATIC_REQUIRE(with_input("input(1, 2)", "") == "line 1: TypeError: input expected at most 1 argument, got 2");
  STATIC_REQUIRE(with_input("input(prompt='a')", "") == "line 1: TypeError: input() takes no keyword arguments");
  STATIC_REQUIRE(with_input("try:\n    input()\nexcept EOFError:\n    print('done')", "") == "done\n");
  STATIC_REQUIRE(exec("input()").exception->type == "EOFError");
}

TEST_CASE("sys.stdin")
{
  STATIC_REQUIRE(with_input("import sys\nprint(repr(sys.stdin.readline()), repr(sys.stdin.readline()))", "a\nb") == "'a\\n' 'b'\n");
  STATIC_REQUIRE(with_input("import sys\nprint(repr(sys.stdin.readline()))", "") == "''\n");
  STATIC_REQUIRE(
      with_input(
          "import sys\nprint(repr(sys.stdin.read(2)), repr(sys.stdin.readline(1)), repr(sys.stdin.readline()), sys.stdin.readlines(), repr(sys.stdin.read()))",
          "abcd\nef\ng\nh"
      )
      == "'ab' 'c' 'd\\n' ['ef\\n', 'g\\n', 'h'] ''\n"
  );
  STATIC_REQUIRE(
      with_input("import sys\nprint(sys.stdin.readlines(3), sys.stdin.readlines(0))", "ab\ncd\nef\ng\n") == "['ab\\n', 'cd\\n'] ['ef\\n', 'g\\n']\n"
  );
  STATIC_REQUIRE(with_input("import sys\nprint(repr(sys.stdin.read(-1)), repr(sys.stdin.read(None)))", "a\r\nb") == "'a\\r\\nb' ''\n");
  STATIC_REQUIRE(with_input("import sys\nfor line in sys.stdin:\n    print(line.strip() * 2)", "a\nb\n") == "aa\nbb\n");
  STATIC_REQUIRE(with_input("import sys\ninput = sys.stdin.readline\nprint(int(input()) + int(input()))", "1\n2\n") == "3\n");
  STATIC_REQUIRE(with_input("import sys\nprint(input(), sys.stdin.readline(), input())", "a\nb\nc\n") == "a b\n c\n");
  STATIC_REQUIRE(with_input("import sys\nprint('b\\n' in sys.stdin, repr(sys.stdin.read()), 'x' in sys.stdin)", "a\nb\nc") == "True 'c' False\n");
  STATIC_REQUIRE(with_input("import sys\na, *b = sys.stdin\nprint(repr(a), b)", "a\nb\nc") == "'a\\n' ['b\\n', 'c']\n");
  STATIC_REQUIRE(with_input("from sys import stdin\nprint(stdin.read())", "x") == "x\n");
  STATIC_REQUIRE(with_input("from sys import stdin as f, stdin\nprint(f is stdin)", "") == "True\n");
  STATIC_REQUIRE(with_input("from sys import (stdin,)\nprint(stdin.read())", "x") == "x\n");
  STATIC_REQUIRE(with_input("from sys import *\nprint(stdin.read())", "x") == "x\n");
  STATIC_REQUIRE(with_input("import sys as s, sys\nprint(s is sys, s == sys, {sys: 1}[s])", "") == "True True 1\n");
  STATIC_REQUIRE(
      with_input("def f():\n    import sys\n    return sys.stdin.read()\nprint(f())\nprint(sys)", "x") == "line 5: NameError: name 'sys' is not defined"
  );
  STATIC_REQUIRE(
      with_input("import sys\nprint(sys, sys.stdin)", "") == "<module 'sys' (built-in)> <_io.TextIOWrapper name='<stdin>' mode='r' encoding='utf-8'>\n"
  );
  STATIC_REQUIRE(with_input("import sys\nprint(sys.stdin.readline)", "") == "<built-in method readline of _io.TextIOWrapper object>\n");
  STATIC_REQUIRE(with_input("import nosuch", "") == "line 1: ModuleNotFoundError: No module named 'nosuch'");
  STATIC_REQUIRE(with_input("import nosuch.path", "") == "line 1: ModuleNotFoundError: No module named 'nosuch'");
  STATIC_REQUIRE(with_input("import sys.x", "") == "line 1: ModuleNotFoundError: No module named 'sys.x'; 'sys' is not a package");
  STATIC_REQUIRE(with_input("from sys.x import y", "") == "line 1: ModuleNotFoundError: No module named 'sys.x'; 'sys' is not a package");
  STATIC_REQUIRE(with_input("from sys import foo", "") == "line 1: ImportError: cannot import name 'foo' from 'sys' (unknown location)");
  STATIC_REQUIRE(with_input("from . import x", "") == "line 1: ImportError: attempted relative import with no known parent package");
  STATIC_REQUIRE(with_input("import sys\nsys.foo", "") == "line 2: AttributeError: module 'sys' has no attribute 'foo'");
  STATIC_REQUIRE(with_input("import sys\nsys.foo(print('x'))", "") == "line 2: AttributeError: module 'sys' has no attribute 'foo'");
  STATIC_REQUIRE(with_input("import sys\nsys.stdin()", "") == "line 2: TypeError: '_io.TextIOWrapper' object is not callable");
  STATIC_REQUIRE(with_input("import sys\nsys.stdin.read('x')", "") == "line 2: TypeError: argument should be integer or None, not 'str'");
  STATIC_REQUIRE(with_input("import sys\nsys.stdin.readline(1, 2)", "") == "line 2: TypeError: readline expected at most 1 argument, got 2");
  STATIC_REQUIRE(with_input("import sys\nlen(sys.stdin)", "") == "line 2: TypeError: object of type '_io.TextIOWrapper' has no len()");
  STATIC_REQUIRE(with_input("import sys\nsys()", "") == "line 2: TypeError: 'module' object is not callable");
  STATIC_REQUIRE(
      with_input("try:\n    import nosuch\nexcept ImportError as e:\n    print(isinstance(e, ModuleNotFoundError), e)", "") == "True No module named 'nosuch'\n"
  );
  // intersection stops reading once it has found every element
  STATIC_REQUIRE(with_input("import sys\nprint({'a\\n'}.intersection(sys.stdin), repr(sys.stdin.readline()))", "a\nb\n") == "{'a\\n'} 'b\\n'\n");
  STATIC_REQUIRE(with_input("import sys\nprint({'a\\n'}.issubset(sys.stdin), repr(sys.stdin.readline()))", "a\nb\n") == "True 'b\\n'\n");
}

TEST_CASE("run with input")
{
  using yk::constpython::options;
  STATIC_REQUIRE(run<"print(int(input()) * 2)", "21\n">() == "42\n");
  STATIC_REQUIRE(run<"import sys\nprint(sys.stdin.read(), end='')", "a\nb\n", options{.capacity = 4}>() == "a\nb\n");
}

TEST_CASE("pow with a modulus")
{
  STATIC_REQUIRE(run<"print(pow(3, 4, 5), pow(-3, 3, 7), pow(3, 3, -7), pow(2, 0, 1), pow(9223372036854775807, 2, 1000000007))">() == "1 1 -1 0 737564071\n");
}

TEST_CASE("edge cases")
{
  STATIC_REQUIRE(run<"a = b = [1]\na *= 2\nprint(b)">() == "[1, 1]\n");
  STATIC_REQUIRE(
      run<"print(range(0) == range(2, 2), range(0, 3, 2) == range(0, 4, 2), range(1, 2) == range(1, 2, 5), range(3) == range(4))">() == "True True True False\n"
  );
  STATIC_REQUIRE(run<R"(print('\xe9' == chr(0xe9), '\101'))">() == "True A\n");
  STATIC_REQUIRE(
      run<"print([1, 2, 3][::9223372036854775807], [1, 2, 3][::-9223372036854775807 - 1], 5 in range(10, 0, -9223372036854775807 - 1))">() == "[1] [3] False\n"
  );
  STATIC_REQUIRE(exception_text("format(5, '.2')") == "line 1: ValueError: Precision not allowed in integer format specifier");
  STATIC_REQUIRE(exception_text("format(-1, 'c')") == "line 1: OverflowError: %c arg not in range(0x110000)");
  STATIC_REQUIRE(exception_text("format(5, ',b')") == "line 1: ValueError: Cannot specify ',' with 'b'.");
  STATIC_REQUIRE(run<"print(format(5, '_b'))">() == "101\n");
}

TEST_CASE("ranges spanning most of int")
{
  STATIC_REQUIRE(run<"r = range(-9223372036854775807, 9223372036854775807, 2)\nprint(9223372036854775805 in r, 9223372036854775806 in r)">() == "True False\n");
}
