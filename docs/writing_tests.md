# Writing tests

## A first test file

Put a test function in `cases.hpp` and mark it with `[[gentest::test]]`.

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

} // namespace greeting
```

Add the header to the test target. Gentest reads the attributes at build
time and registers the tests. See the [complete CMake project](../README.md#quick-start).

```cmake
add_executable(my_tests cases.hpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_link_libraries(my_tests PRIVATE gentest::gentest_main)
gentest_attach_codegen(my_tests)
gentest_discover_tests(my_tests)
```

Use [assertions](assertions.md) to check values and [fixtures](fixtures.md)
to share setup.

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

#include "gentest/attributes.h"

namespace parser {

[[gentest::test]]
void empty_input();

} // namespace parser
```

If `cases.cpp` only needs assertions, include `gentest/assertions.h` to avoid
parsing the notification and recording APIs. Use `gentest/test.h` when you
also need logging, skipping or recording.

```cpp
#include "cases.hpp"

#include "gentest/assertions.h"

#include <string>

using namespace gentest::asserts;

namespace parser {

void empty_input() {
    const std::string input;
    EXPECT_TRUE(input.empty());
}

} // namespace parser
```

### Scan just the declarations

If a change to a test body triggers code generation, pass the declaration
headers to `SOURCES`. CMake still compiles `cases.cpp`. The generator reads
`cases.hpp` and its includes, so your test can change without a new scan.

```cmake
add_executable(my_tests cases.cpp cases.hpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_link_libraries(my_tests PRIVATE gentest::gentest_main)
gentest_attach_codegen(my_tests SOURCES cases.hpp)
gentest_discover_tests(my_tests)
```

Keep each declaration header self-contained. List every header needed to
reach the cases. A declaration hidden behind a macro defined only in
`cases.cpp` will be missed. Put shared definitions and include paths on
the target. CMake header file sets are also scanned. For named modules,
use [`MODULE_REGISTRATION`](modules.md) with `FILE_SET`.

If many source files include the same large headers, try a private
precompiled header on an object library that builds the test bodies.
The [declaration headers example](../examples/declaration_headers/)
shows that layout and how to limit parallel scans.

You can also call `target_precompile_headers()` on the attached target. The
generator reads the header as text. To share one precompiled header with
`REUSE_FROM`, build it in a target that has no attached codegen.

A file that you build yourself and pass with `-include-pch` is read as it is.
Build it with the Clang version of the generator and list it in `DEPENDS`.

### Generated headers

Code generation waits for the targets that `my_tests` links, so a linked
library can generate a header that your tests include. For an imported
library, name the target that builds it:

```cmake
add_library(ext::service INTERFACE IMPORTED)
add_dependencies(ext::service service_build)
target_link_libraries(my_tests PRIVATE ext::service)
```

List any other producer in `DEPENDS`:

```cmake
add_custom_target(generate_tables COMMAND make_tables tables.hpp)
gentest_attach_codegen(my_tests DEPENDS generate_tables)
```

A linked library still needs an entry in `DEPENDS` in two cases:

- You link it through a generator expression, such as `$<BUILD_INTERFACE:tables>`.
- The directory that calls `gentest_attach_codegen()` cannot see the imported
  library. Name its producer, such as `service_build`. Only the directory that
  imports a library and those below it see it, unless it is `GLOBAL`.

### Tests in a library

Put shared tests in an object library and link it to each executable:

```cmake
add_library(parser_tests OBJECT parser_cases.cpp parser_cases.hpp)
target_compile_features(parser_tests PUBLIC cxx_std_20)
target_link_libraries(parser_tests PUBLIC gentest::gentest)
gentest_attach_codegen(parser_tests)

target_link_libraries(my_tests PRIVATE parser_tests)
```

The linker drops tests from a static library, because nothing refers to them
by name. If you need one, link the whole archive and tell
`gentest_attach_codegen()` that you do:

```cmake
gentest_attach_codegen(parser_tests LINKED_WHOLE_ARCHIVE)
target_link_libraries(my_tests PRIVATE
    "$<LINK_LIBRARY:WHOLE_ARCHIVE,parser_tests>")
```

## Attribute spelling

gentest attributes are standard C++ attributes in the `gentest` namespace. Write
a single attribute as `[[gentest::...]]` and a list as `[[using gentest: ...]]`:

```cpp
[[gentest::test]]
inline void add() {}

[[using gentest: test, skip("waiting for implementation")]]
inline void subtract() {}
```

A macro can stand for the attribute, for a class as well as a function:

```cpp
#define SLOW_TEST(name) [[using gentest: test(name), tag("slow")]]

SLOW_TEST("divide/large")
inline void divide_large_numbers() {}
```

Write names, tags, owners, requirement IDs and skip reasons as string literals.
Adjacent literals are joined, and `R"(...)"` works too. Prefixes such as `u8` and
expressions around a literal are errors.

## Names

By default, gentest joins the enclosing namespaces and the function name
with `/`. An optional name in `[[gentest::test("...")]]` replaces the
function name.

```cpp
namespace net::http {

[[gentest::test]]
inline void parses_status() {} // net/http/parses_status

[[gentest::test("headers/case_insensitive")]]
inline void header_lookup() {} // net/http/headers/case_insensitive

} // namespace net::http
```

[Test selection](test_selection.md) and CTest use the full name. Give a test
a custom name to distinguish overloads or keep a filter working when you
rename the function. Each full name must be unique within the test target.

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
must be a nonempty string literal without NUL characters.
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
| `parameter_rows` | a tuple of names, then tuples of values with optional row IDs | One case per row of values. |
| `range` | name, start, step, end; or name, `"start:step:end"` | One case per value from start to end. |
| `linspace` | name, start, end, count | `count` evenly spaced values. |
| `geom` (aliases `geomspace`, `geospace`) | name, start, factor, count | A geometric sequence of `count` values. |
| `logspace` | name, start exponent, end exponent, count, optional base | `count` values spaced evenly on a log scale (base 10 by default). |
| `template` | a template parameter name, then arguments | One case per template argument. |
| `tag`, `death`, `owner`, `req` (alias `requires`), `skip` | see [Tags and metadata](#tags-and-metadata) | Tags, death-test behavior, owner, requirements and skip reasons. |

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
includes the header. If the header is on an `-isystem` path or in a precompiled
header, list it in the target. Use concrete source paths in `gentest_attach_codegen()` targets.

Call `gentest_attach_codegen()` after all sources and their properties are
set, including those set in subdirectories. Sources added later are compiled
but not scanned, and CMake prints a warning that names them.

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
