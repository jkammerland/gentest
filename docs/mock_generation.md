# Mocks

Use a mock to control what a dependency returns and check how your code
calls it. In the [quick start](#quick-start), a mock clock lets you test a
deadline without waiting.

Gentest reports unmet expectations as test failures. If you already run
[gMock or Trompeloeil](#gmock-and-trompeloeil), you can generate classes
for that framework instead.

## Quick start

Create these four files in one directory. The test should pass if
`seconds_until` reads the clock exactly once and returns 30.

`clock.hpp` is the production header:

```cpp
#pragma once

namespace app {

struct Clock {
    virtual ~Clock()        = default;
    virtual int now() const = 0;
};

inline int seconds_until(const Clock &clock, int deadline) { return deadline - clock.now(); }

} // namespace app
```

In `clock_mocks.hpp`, name the types to mock.

```cpp
#pragma once

#include "clock.hpp"
#include "gentest/mock_fwd.h"

namespace app::mocks {
using ClockMock = gentest::mock<app::Clock>;
} // namespace app::mocks
```

In `CMakeLists.txt`, give the generated header a stable include path with
`HEADER_NAME`. Link the mock target before attaching codegen.

```cmake
cmake_minimum_required(VERSION 3.31)
project(clock_tests LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

gentest_add_mocks(clock_mocks
    DEFS ${CMAKE_CURRENT_SOURCE_DIR}/clock_mocks.hpp
    HEADER_NAME public/clock_mocks.hpp)

add_executable(clock_tests cases.hpp)
target_link_libraries(clock_tests PRIVATE gentest::gentest_main clock_mocks)
gentest_attach_codegen(clock_tests)
gentest_discover_tests(clock_tests)
```

In `cases.hpp`, include the generated header and use the alias from
`clock_mocks.hpp`.

```cpp
#pragma once

#include "clock.hpp"
#include "gentest/test.h"
#include "public/clock_mocks.hpp"

using namespace gentest::asserts;

[[gentest::test]]
inline void seconds_until_deadline() {
    app::mocks::ClockMock clock;
    EXPECT_CALL(clock, now).returns(100);

    EXPECT_EQ(app::seconds_until(clock, 130), 30);
}
```

Build and run the test against your gentest install.

```bash
cmake -S . \
    -B build \
    -G Ninja \
    -DCMAKE_PREFIX_PATH=/path/to/gentest/install
cmake --build build
ctest --test-dir build \
    --output-on-failure
```

For a complete project using `gentest_link_mocks()`, see [examples/05_mocking](../examples/05_mocking).

## Expectations

Set an expectation with `EXPECT_CALL(mock, method)` or
`gentest::expect(mock, &Type::method)`, then chain the options you need. Both
return an expectation handle that you can keep and configure further, until the
mock's first call.

The examples in this section use `app::mocks::StoreMock store;`, a mock of this
interface declared like `ClockMock`, which the code under test calls through
`app::Store &store_ref = store;`:

```cpp
#pragma once

#include <string>
#include <string_view>

namespace app {

struct Store {
    virtual ~Store()                                  = default;
    virtual bool put(std::string_view key, int value) = 0;
    virtual int  get(std::string_view key) const      = 0;
    virtual int &slot(int index)                      = 0;
    virtual bool load(std::string &out)               = 0;
};

} // namespace app
```

### Call counts

| Option | Calls expected |
|---|---|
| no option | exactly one |
| `.times(n)` | exactly `n`; `.times(0)` forbids calls |
| `.allow_more()` | the configured number or more |

A call beyond the expected number fails at once with
`unexpected call to <method>`. Missing calls are reported when the mock is
destroyed.

Several expectations on one method are used in the order you declare them. Each
one takes its `.times(n)` calls, then the next one takes over:

```cpp
EXPECT_CALL(store, get).returns(1);          // the first call returns 1
EXPECT_CALL(store, get).times(2).returns(2); // the next two calls return 2
```

Arguments don't choose between expectations: each call is checked against the
one whose turn it is. An expectation with `.allow_more()` keeps taking calls, so
later ones on the same method are never used.

### Arguments

| Option | Checks |
|---|---|
| `.with(values...)` | each argument with `==` |
| `.where(matchers...)` | each argument with a matcher or a predicate |
| `.where_call(predicate)` | all arguments together |

```cpp
EXPECT_CALL(store, put).with("answer", 42).returns(true);

using namespace gentest::match;
EXPECT_CALL(store, put).where(StartsWith("user:"), InRange(0, 100)).returns(true);

EXPECT_CALL(store, put)
    .where_call([](std::string_view key, int value) { return key.size() <= 8 && value >= 0; })
    .returns(true);
```

- `.with(...)` takes one value per parameter and keeps its own copy, so a
  temporary such as `.with(fmt::format(...))` is safe for a `std::string_view`
  parameter. String parameters (`std::string`, `std::string_view`,
  `const char *`, `char *`) compare by content; a null `const char *` equals
  only `nullptr`. Other values are converted to the parameter type if needed. If
  the parameter type has no usable `==`, `.with(...)` doesn't compile.
  - For `std::unique_ptr` and `std::shared_ptr` parameters, a raw pointer
    compares with `get()` without transferring ownership. For a custom
    owning type, pass the object or use `.where(...)` to compare its address.
  - A number that the parameter type can't hold, such as `.with(300)` for a
    `std::uint8_t` or `.with(-1)` for an unsigned integer, fails the test at
    the expectation. For a `float` parameter, `.with(0.1)` matches `0.1F`.
    Finite values outside the `float` range fail even if conversion would
    produce infinity. Use `.with(std::numeric_limits<float>::infinity())`
    to match infinity.
  - The conversion can use an explicit constructor: `.with(3)` for a
    `std::vector<int>` parameter expects three zeros. Pass the vector itself.
  - The copy is only as deep as the type. For a `std::optional<std::string_view>`
    parameter, pass a `std::string` or text that outlives the mock.
- `.where(...)` takes one matcher per parameter: a `gentest::match` matcher such
  as `Any()`, `Eq(x)`, `InRange(lo, hi)` or `StartsWith(s)`, or a callable that
  takes the argument and returns `bool`. Assertions use the same matchers;
  [Failure diagnostics](failure_diagnostics.md) lists them all and shows how to
  write your own. `.where_args(...)` is another name for `.where(...)`.
- `.where_call(predicate)` passes all arguments, as const references, to one
  predicate.
- Only one kind of check applies: `.where_call(...)` if set, otherwise
  `.where(...)`, otherwise `.with(...)`.
- A call with wrong arguments fails the test, but it counts toward `.times(n)`
  and its action runs.

Parameter types need nothing unless you check them: they may lack
`operator==`, be non-copyable, or be references to abstract classes or streams.

### Results and actions

| Option | Effect |
|---|---|
| `.returns(value)` | stores the value and returns a copy on each call when the value is copyable |
| `.returns_ref(object)` | returns a reference to `object`, for methods that return an lvalue reference |
| `.invokes(callable)` | calls `callable` with the arguments and returns its result |

```cpp
int cell = 0;
EXPECT_CALL(store, slot).returns_ref(cell); // store_ref.slot(3) = 7 writes to cell

EXPECT_CALL(store, load).invokes([](std::string &out) {
    out = "cached";
    return true;
});
```

- For a `std::string` or `std::filesystem::path` result, `.returns(...)` copies
  implicitly convertible text when you set the expectation. For a custom
  owning type, pass the result object itself, as in `.returns(Text{buffer})`.
  If the result is a pointer or a view, keep the text alive.
- `.returns(...)` requires a value result. A move-only value such as
  `std::make_unique<T>()` is moved out by the first call, and later calls
  get the moved-from value. Use `.invokes(...)` to make a fresh object for
  each call.
- `.returns_ref(...)` borrows an addressable lvalue. Keep the object alive
  while its reference is in use. For a method returning `const std::string &`,
  pass a named `std::string`. A temporary string or a string literal won't compile.
- `.invokes(...)` passes the arguments as the method declares them, so the
  callable can assign through a non-const reference, as above, or take
  ownership of a by-value or rvalue-reference argument such as a
  `std::unique_ptr<Job>`. It can also take only const references. The callable
  is stored once, so a `mutable` lambda keeps its state between calls, and it
  may be move-only. Argument checks run before the action.
- For a `std::string_view` result, use
  `.invokes([] { return std::string_view{"alice"}; })` or return a reference
  to a string that outlives the view. Gentest rejects a `std::string` returned
  by value because it would be destroyed before the caller receives the view.
- For a member pointer such as `.invokes(&Shape::area)`, the first argument
  supplies the object. To return a reference, as in `.invokes(&Shape::height)`
  for a method returning `const int &`, the first parameter must be a
  reference, a raw pointer or a `std::reference_wrapper`. A pointer-like
  parameter such as `const std::unique_ptr<Shape> &` must dereference to a
  reference. These rules also apply when a `std::string` member supplies a
  `std::string_view` result. Keep the object alive while using the result.

Without an action, a call returns a value-initialized result such as `0`
or an empty string. **A call that needs a reference or another result that
cannot be value-initialized terminates the process** if it has no action.
Provide `.returns_ref()` or `.invokes()` for every such call, even in nice mode.

### Strict and nice mocks

A gentest mock is strict: a call that no expectation accepts fails the test with
`unexpected call to <method>`. `gentest::make_nice(mock)` relaxes this for the
methods of that mock that have no expectations: their calls are ignored and
return a value-initialized result. `gentest::make_strict(mock)` switches back.

```cpp
app::mocks::StoreMock store;
gentest::make_nice(store);
EXPECT_CALL(store, put).returns(true);
// get() has no expectation: its calls return 0 and don't fail the test.
// put() is checked as usual.
```

Nice mode doesn't change a method that has expectations. Calls beyond its
expected number, including any call to a `.times(0)` method, fail as in strict
mode; add `.allow_more()` to accept them.

### Select the method

Use `EXPECT_CALL` for an unambiguous method name, including a protected method.
For example, if `Processor::process()` calls the protected virtual `transform()`,
set `EXPECT_CALL(processor, transform)` and call `process()` through a
`Processor &` bound to the mock.

For an overload such as `Logger::write(int)`, select the exact signature.

```cpp
// Here logger is a mock of your app::Logger interface.
using WriteInt = void (app::Logger::*)(int);
gentest::expect(logger, static_cast<WriteInt>(&app::Logger::write));
```

Select a hidden or ambiguous virtual overload through its declaring class.
For example, if both `Reader` and `Writer` declare `close()`, a single override
handles calls through either base. Use `gentest::expect(stream, &Reader::close)`
to set its expectation.

Use pointers to methods declared on the target or its bases. Casting a
subclass member pointer back to the target is unsupported. Such a pointer
can pass the signature check even though the mock cannot intercept the call.

For a class with bases or unmocked members, matching a runtime pointer can
require definitions of other methods with the same signature. If a method
is declared but undefined, select the one you need at compile time with
`EXPECT_CALL(mock, read)` or `gentest::expect<&Api::read>(mock, "read")`.

For a method template, select the instantiation your code calls. Use the
function form when a comma would split a macro argument.

```cpp
// The application defines the method templates encode and name.
EXPECT_CALL(codec, encode<int>);
gentest::expect<&T::name<A, B>>(mock, "name");
```

An expectation on an inherited non-virtual or a `final` method fails when you
configure it, including with `.times(0)`. For static templates and types with
bases or unmocked members, use a specialization whose template arguments can
be deduced from its pointer type. When its signature matches an ordinary
method, use a constant pointer. Matching a template pointer can instantiate
other templates with the same signature, so their definitions must also be
valid for those argument types. Gentest rejects pointers it cannot identify.

On MSVC, use `EXPECT_CALL` or `gentest::expect<&T::method>(mock, "method")`
when several methods match the pointer type, even if they differ in
`noexcept`. Gentest rejects ambiguous runtime pointers on this platform.
`ASSERT_CALL` is an alias of `EXPECT_CALL`. Both allow the test to continue.

### Failure messages

Use the reported location to find the expectation that failed.
For example, the second argument here was one less than expected.

```text
argument[1] mismatch for ::app::Store::put: expected 42, got 41 (expectation at cases.hpp:27)
```

An unexpected call has no source location if the method has no expectations.
See [failure diagnostics](failure_diagnostics.md) for adding context.

### Mocks and threads

Configure expectations on the test thread before starting workers.
The first call or verification freezes the configuration. Protect any
mutable state that concurrent actions share.

> [!WARNING]
> A failed mock call on a worker thread aborts the entire run, even if the
> worker [uses the test context](logging_and_threads.md). Configure mocks on
> the test thread.

## Non-virtual, static and template members

| Code under test | How to pass the mock |
|---|---|
| Calls a virtual method | Pass the mock through a base reference or pointer. A `final` method still runs the real implementation. |
| Calls a non-virtual method | Accept the mock type directly, for example through a template parameter. |
| Calls a static method | Call it through the object (`sink.scale(7)`). A qualified call (`Sink::scale(7)`) runs the real function. |

`sink.hpp` has a type without virtual functions and a template that uses it:

```cpp
#pragma once

namespace app {

struct Sink { // no virtual functions
    void       write(int value) { last = value; }
    static int scale(int value) { return value * 2; }
    int        last = 0;
};

template <class SinkLike> void emit(SinkLike &sink, int value) { sink.write(sink.scale(value)); }

} // namespace app
```

With `using SinkMock = gentest::mock<app::Sink>;` in namespace `app::mocks` and
`HEADER_NAME public/sink_mocks.hpp`, a test passes the mock to the template:

```cpp
#pragma once

#include "gentest/test.h"
#include "public/sink_mocks.hpp"
#include "sink.hpp"

[[gentest::test]]
inline void emit_scales_then_writes() {
    app::mocks::SinkMock sink;
    EXPECT_CALL(sink, scale).with(7).returns(70);
    EXPECT_CALL(sink, write).with(70);

    app::emit(sink, 7);
}
```

If the original type has no default constructor, supply the same constructor
arguments to the mock, for example `app::mocks::SeededMock seeded{42};`.
A polymorphic mock can use public constructors inherited by the target.

The generator warns when it omits a default argument, for example when it
contains a C-style cast or a name defined as a macro in the translation unit.
Supply that argument and any earlier arguments explicitly. For virtual
methods, call through the declaring interface to use its original defaults.

## gMock and Trompeloeil

With `BACKEND gmock` or `BACKEND trompeloeil`, `gentest_add_mocks()` generates a
gMock or Trompeloeil mock class from the same mock definitions header, and your
tests use that framework directly. These backends work only through CMake
(with Ninja or Ninja Multi-Config) and only with header `DEFS`.

### gMock

```cmake
find_package(GTest CONFIG REQUIRED)

gentest_add_mocks(clock_gmock_mocks
    DEFS ${CMAKE_CURRENT_SOURCE_DIR}/clock_mocks.hpp
    HEADER_NAME public/clock_gmock_mocks.hpp
    BACKEND gmock
    LINK_LIBRARIES GTest::gmock)

add_executable(clock_gtest_tests clock_gtest_tests.cpp)
target_link_libraries(clock_gtest_tests PRIVATE clock_gmock_mocks GTest::gtest_main)
```

`clock_gtest_tests.cpp` is an ordinary GoogleTest source file:

```cpp
#include "clock.hpp"
#include "public/clock_gmock_mocks.hpp"

#include <gmock/gmock.h>
#include <gtest/gtest.h>

TEST(Clock, SecondsUntil) {
    app::mocks::ClockMock clock;
    EXPECT_CALL(clock, now()).WillOnce(::testing::Return(100));

    EXPECT_EQ(app::seconds_until(clock, 130), 30);
}
```

### Trompeloeil

```cmake
find_package(trompeloeil CONFIG REQUIRED)

gentest_add_mocks(clock_trompeloeil_mocks
    DEFS ${CMAKE_CURRENT_SOURCE_DIR}/clock_mocks.hpp
    HEADER_NAME public/clock_trompeloeil_mocks.hpp
    BACKEND trompeloeil
    LINK_LIBRARIES trompeloeil::trompeloeil)

add_executable(clock_trompeloeil_tests clock_trompeloeil_tests.cpp)
target_link_libraries(clock_trompeloeil_tests PRIVATE clock_trompeloeil_mocks trompeloeil::trompeloeil)
```

`clock_trompeloeil_tests.cpp` is a standalone program:

```cpp
#include "clock.hpp"
#include "public/clock_trompeloeil_mocks.hpp"

#include <trompeloeil/mock.hpp>

int main() {
    app::mocks::ClockMock clock;
    REQUIRE_CALL(clock, now()).RETURN(100);
    return app::seconds_until(clock, 130) == 30 ? 0 : 1;
}
```

### Generated class names

For both third-party backends, `app::Clock` generates `app::mocks::ClockMock`.
Use the same name for your alias to keep the test code consistent across
backends. Set expectations with the framework's own API.

For a type with virtual functions the generated class is `final`, so gMock
cannot wrap it in `testing::NiceMock` or `testing::StrictMock`. Use a runner
that initializes gMock and choose how to handle calls without expectations.

| gMock flag | Behavior |
|---|---|
| `--gmock_default_mock_behavior=0` | Allow the call silently. |
| `--gmock_default_mock_behavior=1` | Warn (default). |
| `--gmock_default_mock_behavior=2` | Fail the test. |

### Execution and reports

With these backends, test registration, failures, exit status and reports
belong to the framework that runs the tests. Register the gMock example's cases
with CTest through CMake's GoogleTest module:

```cmake
include(CTest)
enable_testing()
include(GoogleTest)
gtest_discover_tests(clock_gtest_tests)
```

```bash
ctest --test-dir build \
    --output-on-failure
./build/clock_gtest_tests \
    --gtest_filter=Clock.SecondsUntil \
    --gtest_output=xml:gtest.xml
```

Register the standalone Trompeloeil program as one CTest test.

```cmake
add_test(NAME clock_trompeloeil_tests COMMAND clock_trompeloeil_tests)
```

With a custom runner, initialize the framework and return a nonzero exit
code on failure. The [doctest and gMock example](../tests/cmake/third_party_mock_consumers/doctest_consumer.cpp)
calls `InitGoogleMock` and checks `testing::Test::HasFailure()` after the run.
Use the gentest backend to include expectations in gentest's JUnit and
Allure reports.

## `gentest_add_mocks()` reference

```cmake
gentest_add_mocks(<target>
    DEFS <file>...
    [HEADER_NAME <path>]
    [OUTPUT_DIR <dir>]
    [BACKEND gentest|gmock|trompeloeil]
    [LINK_LIBRARIES <item>...]
    [DEPENDS <target-or-file>...]
    [BASE_DIRS <dir>...]
    [CLANG_ARGS <arg>...]
    [MODULE_NAME <name>])
```

| Argument | What to provide |
|---|---|
| `DEFS` | Headers containing mock aliases or [module interfaces](#named-module-mocks). Use one kind per target. |
| `HEADER_NAME` | Stable include path under `OUTPUT_DIR` for header mocks. The default name contains a hash. |
| `MODULE_NAME` | Import name for module mocks. |
| `OUTPUT_DIR` | A unique output directory per target. Relative paths start at `CMAKE_CURRENT_BINARY_DIR`. Multi-config builds add a directory per configuration. |
| `BACKEND` | `gentest` (default), `gmock` or `trompeloeil`. |
| `LINK_LIBRARIES` | Public dependencies, including libraries whose headers the definitions use and any third-party mock framework. |
| `DEPENDS` | Additional [generated inputs](#generated-inputs-and-depends). |
| `BASE_DIRS` | [Include roots](#defs-include-paths-and-base_dirs) for the definitions. |
| `CLANG_ARGS` | Flags for parsing definitions during code generation only. |

### Link mock targets

If you attach codegen before adding mocks, use `gentest_link_mocks()` so
the test can see the generated files during code generation.

```cmake
gentest_attach_codegen(clock_tests)
gentest_link_mocks(clock_tests PRIVATE clock_mocks)
```

This helper also works before codegen attachment. It accepts multiple mock
targets and defaults to `PRIVATE`. Use `PUBLIC` or `INTERFACE` to propagate
the dependency to consumers.

### Other build systems

Meson, Xmake and Bazel have their own mock helpers, which generate gentest mocks
only; see the Mocks sections of [Meson](buildsystems/meson.md),
[Xmake](buildsystems/xmake.md) and [Bazel](buildsystems/bazel.md).

### DEFS are public headers

Consumers need access to the headers included by your definitions.
Pass the production library in `LINK_LIBRARIES`, or install an adjacent
header with the definitions.

```cmake
target_sources(clock_mocks PUBLIC
    FILE_SET gentest_explicit_mock_defs FILES ${CMAKE_CURRENT_SOURCE_DIR}/clock.hpp)
```

### DEFS include paths and `BASE_DIRS`

Use `BASE_DIRS` to control how consumers include the definitions. Here the
public include root is `include/`, so the definitions are available as
`<app/clock_mocks.hpp>`.

```cmake
gentest_add_mocks(clock_mocks
    DEFS ${PROJECT_SOURCE_DIR}/include/app/clock_mocks.hpp
    BASE_DIRS ${PROJECT_SOURCE_DIR}/include
    HEADER_NAME public/clock_mocks.hpp)
```

By default, paths are relative to the current binary directory for files
under it and to the current source directory otherwise. Set explicit,
non-overlapping roots for files outside those directories.

Use distinct include paths across all mock targets that a consumer links
or installs together. If two definitions both resolve to `<mocks.hpp>`,
keep a namespace directory in each path, such as `<app/mocks.hpp>` and
`<db/mocks.hpp>`. Give the generated header its own path too.

### Generated inputs and `DEPENDS`

If a definition includes a generated header, list its producer in
`DEPENDS`. You can omit producers already defined as targets in `LINK_LIBRARIES`.

```cmake
gentest_add_mocks(clock_mocks
    DEFS clock_mocks.hpp
    DEPENDS generate_clock_headers)
```

## Named-module mocks

Use the gentest backend. Pass primary interfaces (`.cppm`, `.ccm`, `.cxxm`,
`.ixx` or `.mxx`) as `DEFS` and set `MODULE_NAME` in place of `HEADER_NAME`.
[Mock types from modules](modules.md#mock-types-from-modules) shows the
complete project, including the import in the test.

## Install and export a mock target

Install a mock target with its two file sets: `gentest_explicit_mock_headers`
(the generated headers) and `gentest_explicit_mock_defs` (your `DEFS`). Install
the headers that the `DEFS` include too, through their library or the `DEFS`
file set ([DEFS are public headers](#defs-are-public-headers)).

```cmake
include(GNUInstallDirs)
include(CMakePackageConfigHelpers)

install(TARGETS clock_mocks
    EXPORT clock_mocksTargets
    FILE_SET gentest_explicit_mock_headers DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
    FILE_SET gentest_explicit_mock_defs DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})
install(EXPORT clock_mocksTargets
    NAMESPACE app::
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/clock_mocks)

configure_package_config_file(clock_mocksConfig.cmake.in
    ${CMAKE_CURRENT_BINARY_DIR}/clock_mocksConfig.cmake
    INSTALL_DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/clock_mocks)
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/clock_mocksConfig.cmake
    DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/clock_mocks)
```

The package config file finds what the mock target links. A gentest mock target
links `gentest::gentest`, so `clock_mocksConfig.cmake.in` is:

```cmake
@PACKAGE_INIT@

include(CMakeFindDependencyMacro)
find_dependency(gentest CONFIG REQUIRED)

include("${CMAKE_CURRENT_LIST_DIR}/clock_mocksTargets.cmake")
```

A consumer project links the exported target and includes
`public/clock_mocks.hpp` as before:

```cmake
find_package(gentest CONFIG REQUIRED)
find_package(clock_mocks CONFIG REQUIRED)

add_executable(clock_tests cases.hpp)
target_link_libraries(clock_tests PRIVATE gentest::gentest_main app::clock_mocks)
gentest_attach_codegen(clock_tests)
```

A gMock or Trompeloeil mock target doesn't link `gentest::gentest`; its package
config file calls `find_dependency(GTest CONFIG REQUIRED)` or
`find_dependency(trompeloeil CONFIG REQUIRED)` instead.

A mock target with module `DEFS` has other file sets; see
[Named modules](modules.md).

## Limitations

### Choosing a type

Choose a complete, non-`final` class or struct with an accessible destructor.
Define it in a header or [module interface](modules.md#rules-for-module-mocks)
before declaring the alias. Avoid local classes and anonymous namespaces.
A polymorphic type needs an accessible constructor beyond copy or move.
For a template specialization, prefer type and integral arguments. A class
value or a pointer to an array element can require names the generator
cannot qualify in the mock header.

### Choosing methods

Mock public and protected methods declared on the target and inherited virtual
methods. Inherited non-virtual methods run the original code on polymorphic
targets and are absent from non-polymorphic mocks. Private and deleted methods
are omitted, as are allocation and deallocation operators.

Use explicit return types for member templates. The generator rejects
abbreviated and constrained member templates and templates with deduced or
parameter-dependent `decltype` returns.

Avoid private or `final` pure virtuals, conversion operators, C-style variadics,
`va_list` parameters, `volatile` methods and pure virtual assignment operators.

| Backend | Additional constraints |
|---|---|
| gentest | The method name `mock` is reserved. |
| gMock and Trompeloeil | Keep the alias in a separate header. Use namespace-level types without class template specializations, static methods, method templates or overloaded operators. Default arguments must leave forwarding overloads unambiguous. |
| Trompeloeil | Omit ref-qualified methods (`&` and `&&`). |
