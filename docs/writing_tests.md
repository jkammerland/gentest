# Writing tests

A gentest case is a C++ function marked with an attribute. This page shows where
cases live, how to mark and name them, and which tags and metadata they can
carry. For the checks you call inside a case, see [Assertions](assertions.md).

## A first test file

Declare cases in a header. This header is a complete test file:

```cpp
#pragma once

#include "gentest/test.h"

#include <string>

using namespace gentest::asserts;

namespace greeting {

[[gentest::test]]
inline void default_name() {
    const std::string text = "hello";
    EXPECT_EQ(text.size(), 5u);
}

[[using gentest: test("format/with_name"), tag("fast")]]
inline void with_name() {
    const std::string text = "hello " + std::string("gentest");
    EXPECT_EQ(text, "hello gentest");
}

} // namespace greeting
```

Make the header a source of a test target and attach codegen:

```cmake
add_executable(my_tests cases.hpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_link_libraries(my_tests PRIVATE gentest::gentest_main)
gentest_attach_codegen(my_tests)
gentest_discover_tests(my_tests)
```

`gentest_attach_codegen()` runs `gentest_codegen` during the build and adds
generated registration sources to the target. `gentest::gentest_main` provides
`main()`, and `gentest_discover_tests()` registers each case with CTest. The
[README](../README.md) shows the whole project, and the install guides for
[Linux](install/linux.md), [macOS](install/macos.md) and
[Windows](install/windows.md) walk through a first build.

`./my_tests --list` shows the two cases:

```text
greeting/default_name (cases.hpp:12)
greeting/format/with_name [gentest:tags=fast] (cases.hpp:18)
```

`gentest/test.h` provides what an ordinary case needs: the checks, skip and
xfail, logging and failure context. Coroutine tests also include
`gentest/async.h` (see [Async tests](async.md)). Fixture setup and teardown
hooks and the runner API need `gentest/runner.h`, which provides everything in
both. Code in named modules uses `import gentest;` instead.

## Where cases live

For header registration, include the annotated header from a target source
file or list it in the target’s sources or header file set.
Give the function external linkage.
Keep it outside anonymous namespaces and omit `static`.

| Where you want the test body | What to write |
|---|---|
| [Header only](../examples/hello_header_only) | Define the function inline as in the first example. Function templates can omit `inline`. |
| [Separate source file](../examples/hello) | Declare the case in the header and define it in a compiled `.cpp` file. |
| [Named module](modules.md) | Export the case from the module interface and use `MODULE_REGISTRATION`. |

### Out-of-line definitions

Put the attribute only on the declaration in `cases.hpp`. Make any fixture
or parameter types visible there too.

```cpp
#pragma once

#include "gentest/test.h"

namespace parser {

[[using gentest: test("empty_input")]]
void empty_input();

} // namespace parser
```

`cases.cpp`:

```cpp
#include "cases.hpp"

#include <string>

using namespace gentest::asserts;

namespace parser {

void empty_input() {
    const std::string input;
    EXPECT_TRUE(input.empty());
}

} // namespace parser
```

List both files in the target:

```cmake
add_executable(my_tests cases.cpp cases.hpp)
```

## Attribute spelling

gentest attributes are standard C++ attributes in the `gentest` namespace. Write
a single attribute as `[[gentest::...]]` and a list as `[[using gentest: ...]]`:

```cpp
[[gentest::test("math/add")]]
inline void add() {}

[[using gentest: test("math/subtract"), tag("slow"), req("BUG-123")]]
inline void subtract() {}
```

Keep the attribute next to the declaration. If you use `#if`, put the
attribute and the declaration inside the same conditional block. A directive
between them can silently leave the case out of the test list.

## Names

A case's full name is its namespace path and its base name, joined by `/`:

- The base name is the argument of `test("...")`. Without an argument, it is
  the function name.
- The namespace path is the enclosing named namespaces, joined by `/`.

```cpp
namespace net::http {

[[gentest::test]]
inline void parses_status() {} // net/http/parses_status

[[gentest::test("headers/case_insensitive")]]
inline void header_lookup() {} // net/http/headers/case_insensitive

} // namespace net::http
```

You select cases by these names (see [Test selection](test_selection.md)), and
CTest uses them as test names. Pass a name to
`test("...")` to keep it stable when you rename the function, or to tell
overloads apart. Choose a unique name within the test target.

Template and parameterized cases add their template arguments and parameter
values to the name, as in `sort<int>` or `bounded_value(-1)`. See
[Parameters and templates](parameters.md).

### Suites

The enclosing namespace sets the suite and determines which
[shared fixtures](fixtures.md#where-shared-fixtures-are-visible) a case can use.
A slash in a test name lets you select a subgroup without changing its suite.

```bash
./my_tests --filter='net/http/headers/*'
```

## Tags and metadata

Tags and metadata are attributes on the case declaration:

```cpp
#pragma once

#include "gentest/test.h"

namespace net::io {

[[using gentest: tag("slow"), owner("team-io"), req("REQ-1")]]
inline void read() {}

} // namespace net::io
```

Use `tag("integration", "gpu")` for labels chosen by your project. Tags are
available before execution for selection and CTest discovery. Each argument
must be a nonempty ordinary or raw string literal without NUL characters.
Ordinary literals support C++20 escape sequences; raw literals preserve their text.
You may repeat `tag(...)`; duplicate labels are combined ignoring ASCII case,
retaining the first spelling. Labels such as
`linux` and `windows` can coexist and have no platform or execution behavior.

| Attribute | Meaning |
|---|---|
| `tag("integration", ...)` | User-defined labels for selection and reporting. |
| `owner("team-runtime")` | Declared owner metadata. Takes one string and appears once per case; it does not add a tag. |
| `req("BUG-123", ...)` | Requirement IDs for traceability. `requires(...)` is an alias. See [Traceability](traceability_standards.md). |
| `death` | Marks a death test, excluded unless `--include-death` is passed. See [Death tests](death_tests.md). |
| `skip("reason")` | Reports the case as skipped without executing it. The reason is optional. See [Assertions](assertions.md). |

A label has no execution semantics: `tag("death")` is an ordinary label, while
`death` is a behavioral attribute. Unknown attribute names are errors; arbitrary
labels belong inside `tag(...)`.

Use [runtime properties](recording.md) for facts learned during execution,
such as a random seed or device name. Those properties are unavailable during
selection or discovery, and do not change declared metadata.

The metadata shows up here:

- `--list` prints it after the name. For the example above:

  ```text
  net/io/read [gentest:tags=slow;requires=REQ-1;owner=team-io] (cases.hpp:8)
  ```

- `--list-tags` prints every tag in the test target, in lowercase.
- `--tag` and `--exclude-tag` select cases by tag, ignoring ASCII case. See
  [Test selection](test_selection.md).
- `--list-json` writes `tags`, `requirements`, `owner`, `is_death`, `skipped` and
  `skipReason` for each case. See [Test inventory](test_inventory.md).
- JUnit reports write each requirement as
  `<property name="requirement" value="..."/>`, and Allure reports add `tag` and
  `requirement` labels. See [Reports](reports.md).
- `gentest_discover_tests()` adds each tag as a CTest label, so
  `ctest -L slow` runs the slow cases. See [CTest integration](discover_tests.md).

[examples/metadata](../examples/metadata) exports this metadata from a small
test target.

## Attribute reference

A function attribute can mark a case on its own. For example,
`[[gentest::tag("slow")]]` declares a test named after the function.

For class attributes, see [fixture lifetimes](fixtures.md#lifetimes).

| Attribute | Arguments | Meaning |
|---|---|---|
| `test` | none, or one name | A test case. |
| `bench` (alias `benchmark`) | one name | A benchmark. See [Benchmarks](benchmarks.md). |
| `jitter` | one name | A jitter measurement. See [Benchmarks](benchmarks.md). |
| `baseline` | none | The measured case that reports compare the other cases in its suite against. |
| `items_per_call` (alias `ops_per_call`) | a positive integer | Logical items one timed call processes. |
| `bench_once` | none | Runs a benchmark exactly once, without calibration or warmup. |
| `bench_warmup` | an integer, 0 or more | Warmup epochs for this benchmark. |
| `bench_time` | `"runner"` or `"supplied"` | Who times the benchmark: the runner (the default), or your code (needs `bench_once`). |
| `parameters` | a parameter name, then values | One case per value. See [Parameters](parameters.md). |
| `parameters_pack` | a tuple of names, then tuples of values with optional row IDs | One case per row of values. |
| `range` | name, start, step, end; or name, `"start:step:end"` | One case per value from start to end. |
| `linspace` | name, start, end, count | `count` evenly spaced values. |
| `geom` (aliases `geomspace`, `geospace`) | name, start, factor, count | A geometric sequence of `count` values. |
| `logspace` | name, start exponent, end exponent, count, optional base | `count` values spaced evenly on a log scale (base 10 by default). |
| `template` | a template parameter name, then arguments | One case per template argument. |
| `tag`, `death`, `owner`, `req` (alias `requires`), `skip` | see [Tags and metadata](#tags-and-metadata) | Tags, death-test behavior, owner, requirements and static skip. |

`baseline` and `items_per_call` need `bench` or `jitter` on the same
declaration. `bench_once`, `bench_warmup` and `bench_time` need `bench` and
can't be combined with `test` or `jitter`. [Benchmarks](benchmarks.md) explains
them.

## Member tests

Member tests, annotated member functions of a class, are deprecated (see
[DEPRECATIONS.md](../DEPRECATIONS.md)). Write a free function that takes the
fixture as a parameter instead. A member test's base name is
`FixtureType/method`; [Fixtures](fixtures.md) describes how it gets its
fixture.

## If a case is missing

Check `./my_tests --list` after rebuilding. Make sure the target lists or
includes the header as a project header. Headers on an `-isystem` path are
ignored. Use concrete source paths in `gentest_attach_codegen()` targets.

If multiple source files include the header, keep the same declaration and
attributes in every build configuration that contributes to the executable.

## Related pages

- [Assertions](assertions.md): checks, exceptions, skip and xfail.
- [Failure diagnostics](failure_diagnostics.md): failure context, matchers and
  mock failure locations.
- [Parameters](parameters.md), [Fixtures](fixtures.md),
  [Death tests](death_tests.md), [Async tests](async.md),
  [Benchmarks](benchmarks.md) and [Mocks](mock_generation.md) for the other
  kinds of cases.
- [Logging and threads](logging_and_threads.md): `gentest::log()` and checks in
  multi-threaded tests.
