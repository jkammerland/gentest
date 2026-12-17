# Named modules

Use `import gentest;` in a C++20 module and export the cases you want to run.
[Start with two tests](#quick-start) or [mock a service](#mock-types-from-modules).

Keep [header-based tests](writing_tests.md) in a separate target. Each target
uses one registration mode, and only module registration supports imports.

## Requirements

Use CMake 3.31 or newer with Ninja 1.11 or newer (single or multi-config).
Install `clang-scan-deps` for code generation even if you compile with GCC or MSVC.

| Compiler | What to use |
|---|---|
| GCC | 15 or newer, or 16 or newer for ThreadSanitizer. |
| Clang | 16 or newer with matching `clang-scan-deps`. For `clang-cl`, use 19.1 or newer. |
| macOS | [LLVM Clang](install/macos.md#use-named-modules) for module scanning. |
| MSVC | Visual Studio 2022 17.4 or newer (MSVC 19.34+). |

### Build gentest with its module interfaces

To use `import gentest;`, add this flag when configuring **gentest**.
For `add_subdirectory()` or `FetchContent`, set it when configuring your project.

```text
-DGENTEST_ENABLE_PUBLIC_MODULES=ON
```

The default build omits the interfaces. Use `GENTEST_ENABLE_PUBLIC_MODULES=AUTO`
for builds that can fall back to headers on unsupported toolchains.

## Quick start

Create these three files in an empty directory. CTest will discover
`demo/addition` and `demo/fixture`.

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.31)
project(my_tests LANGUAGES CXX)

include(CTest)

# Match the C++ dialect of the imported modules.
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(gentest CONFIG REQUIRED)

add_executable(my_tests main.cpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_sources(my_tests PRIVATE
  FILE_SET module_cases TYPE CXX_MODULES FILES
    cases.cppm)
target_link_libraries(my_tests PRIVATE
    gentest::gentest
    gentest::gentest_runtime)

gentest_attach_codegen(my_tests
    MODULE_REGISTRATION
    FILE_SET module_cases)
gentest_discover_tests(my_tests)
```

`cases.cppm`:

```cpp
export module my.tests;

import gentest;

using namespace gentest::asserts;

export namespace demo {

struct Counter : gentest::FixtureSetup {
    void setUp() override { value = 7; }
    int value = 0;
};

[[gentest::test]]
void addition() {
    EXPECT_EQ(2 + 2, 4);
}

[[gentest::test("fixture")]]
void uses_fixture(Counter& counter) {
    EXPECT_EQ(counter.value, 7);
}

} // namespace demo
```

`main.cpp`:

```cpp
import gentest;

auto main(int argc, char** argv) -> int {
    return gentest::run_all_tests(argc, argv);
}
```

Configure, build and run it against your gentest install:

```bash
cmake -S . \
    -B build \
    -G Ninja \
    -DCMAKE_PREFIX_PATH=/path/to/gentest/install
cmake --build build
ctest --test-dir build \
    --output-on-failure
```

To let gentest provide `main()`, use `add_executable(my_tests)` without
`main.cpp` and replace
`gentest::gentest_runtime` with `gentest::gentest_main`. Keep
`gentest::gentest` for the module interfaces. See the complete
[hello_modules project](../examples/hello_modules/).

## Write cases in a module

### Export what codegen registers

Registration imports your module just like another consumer. Export the
following names from the primary interface, for example in an
`export namespace` as in the [quick start](#quick-start).

- Annotated cases.
- Fixture types, including shared fixtures. You can export an alias for a
  type from the global module fragment.
- Names used in `template(...)` arguments and `parameters(...)` values.

### Where definitions can live

For a short case, keep the body with its declaration. For faster rebuilds,
export the declaration and put the body in an implementation unit.
Editing the body then leaves test registration and importing modules alone.

If the [declarations](../examples/hello_modules/cases.cppm) only use gentest
attributes, they need no import. You can import `gentest.assertions` in
[the implementation](../examples/hello_modules/cases_impl.cpp) alone.

If you move a template body there, explicitly instantiate every type you test.

`cases.cppm`:

```cpp
export module my.tests;

import gentest;

export namespace demo {

struct Counter : gentest::FixtureSetup {
    void setUp() override { value = 7; }
    int value = 0;
};

[[using gentest: test("declared_here")]]
void declared_here(Counter& counter);

template <typename T>
[[using gentest: test("sizes"), template(T, int, long)]]
void sizes();

[[using gentest: test("async")]]
gentest::awaitable<void> async_case();

} // namespace demo
```

`cases_impl.cpp`:

```cpp
module;

#include <coroutine>
#include <memory>

module my.tests;

import gentest;

namespace demo {

void declared_here(Counter& counter) {
    gentest::asserts::EXPECT_EQ(counter.value, 7);
}

template <typename T>
void sizes() {
    gentest::asserts::EXPECT_TRUE(sizeof(T) >= sizeof(int));
}

template void sizes<int>();
template void sizes<long>();

gentest::awaitable<void> async_case() {
    co_return;
}

} // namespace demo
```

Add the implementation unit as an ordinary source:

```cmake
add_executable(my_tests main.cpp cases_impl.cpp)
```

### What the file set can contain

Put only primary interfaces (`export module name;`) without private module
fragments in the registration file set. It can hold several modules.

Give partitions a separate file set and re-export them from the primary
interface with `export import :part;`.

```cmake
target_sources(my_tests PRIVATE
  FILE_SET module_cases TYPE CXX_MODULES FILES cases.cppm
  FILE_SET module_parts TYPE CXX_MODULES FILES helpers.cppm)

gentest_attach_codegen(my_tests
    MODULE_REGISTRATION
    FILE_SET module_cases)
```

### Coroutine cases

[Async tests](async.md) work in modules too. Two rules apply:

- The unit that defines a coroutine case must include `<coroutine>` in its
  global module fragment, because `import gentest;` doesn't provide it. With
  GCC, include `<memory>` there as well.
- GCC 16.1 and 16.2 fail to load a coroutine definition from a module interface
  in the generated registration source. Declare coroutine cases in the interface
  and define them in an implementation unit, as `async_case` above does. Clang
  accepts both forms.

## Use the gentest modules

```cpp
import gentest;            // Assertions, fixtures, async and runner APIs
import gentest.mock;       // Mock expectations
import gentest.bench_util; // doNotOptimizeAway and clobberMemory
```

If a file only needs assertions and matchers, use the smaller module.
The full module already exports these functions.

```cpp
import gentest.assertions;

void check_answer(int answer) {
    gentest::expect_that(answer, gentest::match::Eq(42));
}
```

[Fixtures](fixtures.md) and [benchmarks](benchmarks.md) work as in headers.

### Assertions and other macros

Modules export no macros. The `EXPECT_*` and `ASSERT_*` names in
`gentest::asserts` are functions, so they work the same after `import gentest;`,
except for these macros, which have function forms:

| With `#include` (macro) | With `import` (function) |
|---|---|
| `EXPECT_THROW(statement, E)`, `ASSERT_THROW(statement, E)` | `EXPECT_THROW<E>(callable)`, `ASSERT_THROW<E>(callable)` |
| `EXPECT_NO_THROW(statement)`, `ASSERT_NO_THROW(statement)` | `EXPECT_NO_THROW(callable)`, `ASSERT_NO_THROW(callable)` |
| `EXPECT_CALL(mock, method)`, `ASSERT_CALL(mock, method)` | `gentest::expect(mock, &Type::method)` |

[Assertions](assertions.md) shows both forms of the exception checks and lists
the lowercase names, such as `gentest::expect_eq` and `gentest::require`, which
work the same after `import gentest;`. The opt-in macro headers
`gentest/analyzer_assertions.h` and `gentest/assert_libassert.h` have no module
form.

## Mock types from modules

Keep `main.cpp` from the [quick start](#quick-start). Add two files in a
`mocks/` directory, then replace the build file and test module below.

`mocks/service.cppm` defines the type to mock:

```cpp
export module my.service;

export namespace demo {

struct Service {
    virtual ~Service() = default;
    virtual int compute(int arg) = 0;
};

} // namespace demo
```

`mocks/mock_defs.cppm` is the mock definitions module. It names each mock with
`gentest::mock<T>`:

```cpp
export module my.mock_defs;

import gentest.mock;
export import my.service;

export namespace demo::mocks {

using ServiceMock = gentest::mock<demo::Service>;

} // namespace demo::mocks
```

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.31)
project(my_tests LANGUAGES CXX)

include(CTest)
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(gentest CONFIG REQUIRED)

gentest_add_mocks(my_service_mocks
  DEFS
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/service.cppm
    ${CMAKE_CURRENT_SOURCE_DIR}/mocks/mock_defs.cppm
  BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/mocks
  MODULE_NAME my.service_mocks)

add_executable(my_tests main.cpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_sources(my_tests PRIVATE
  FILE_SET module_cases TYPE CXX_MODULES FILES
    cases.cppm)

# Link mock targets before gentest_attach_codegen().
target_link_libraries(my_tests PRIVATE
    gentest::gentest
    gentest::gentest_runtime
    my_service_mocks)

gentest_attach_codegen(my_tests
    MODULE_REGISTRATION
    FILE_SET module_cases)
gentest_discover_tests(my_tests)
```

`cases.cppm`:

```cpp
module;

#include <typeinfo> // GCC needs it where mock expectations are set.

export module my.tests;

import gentest;
import my.service_mocks;

using namespace gentest::asserts;

export namespace demo {

[[using gentest: test("mock")]]
void uses_mock() {
    demo::mocks::ServiceMock service;
    gentest::expect(service, &demo::Service::compute).times(1).with(3).returns(9);

    demo::Service& base = service;
    EXPECT_EQ(base.compute(3), 9);
}

} // namespace demo
```

### Rules for module mocks

- Define the type at namespace scope in a primary interface listed in `DEFS`.
  Let the mock target be the only target that builds those modules.
- Import the generated module named by `MODULE_NAME`. It re-exports the
  definitions and the gentest mock API. Create the mock in the test body.
- For types defined in headers, use [header mocks](mock_generation.md)
  in a header registration target.

### Install a module mock target

A mock target built from module `DEFS` publishes three file sets. Install all of
them with the target:

```cmake
include(GNUInstallDirs)

install(TARGETS my_service_mocks
  EXPORT my_service_mocksTargets
  ARCHIVE DESTINATION ${CMAKE_INSTALL_LIBDIR}
  FILE_SET gentest_explicit_mock_module_headers DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  FILE_SET gentest_explicit_mock_modules_private DESTINATION ${CMAKE_INSTALL_INCLUDEDIR}
  FILE_SET gentest_explicit_mock_aggregate_module DESTINATION ${CMAKE_INSTALL_INCLUDEDIR})

install(EXPORT my_service_mocksTargets
  NAMESPACE app::
  DESTINATION ${CMAKE_INSTALL_LIBDIR}/cmake/my_service_mocks)
```

Also install any headers included in the global module fragments.
The package configuration file must find gentest first with
`find_dependency(gentest CONFIG REQUIRED)`. [Installing mocks](mock_generation.md#install-and-export-a-mock-target) shows
the rest of the packaging steps.

## Share registration code across executables

If your project has many test modules, you can compile the support code
for registering cases once. This can speed up clean builds and edits to
shared fixtures. It requires a native Linux build with Clang, Ninja,
CMake 4.5 or later and C++23 `import std;`.

```cmake
cmake_minimum_required(VERSION 4.5)
project(shop_tests LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(gentest CONFIG REQUIRED)

gentest_add_registration_module(test_support)

foreach(suite IN ITEMS checkout catalog)
    add_executable(${suite}_tests)
    target_sources(${suite}_tests PRIVATE
        FILE_SET cases TYPE CXX_MODULES FILES ${suite}.cppm)
    target_link_libraries(${suite}_tests PRIVATE
        gentest::gentest gentest::gentest_main)
    gentest_attach_codegen(${suite}_tests
        MODULE_REGISTRATION
        FILE_SET cases
        REGISTRATION_MODULE test_support)
endforeach()
```

Use the same compiler settings for the support target and the executables
that share it. Your test files keep their usual imports.

## CMake reference

### `gentest_attach_codegen()` with `MODULE_REGISTRATION`

```cmake
gentest_attach_codegen(<target>
  MODULE_REGISTRATION
  FILE_SET <name>
  [REGISTRATION_MODULE <target>]
  [OUTPUT_DIR <dir>]
  [CLANG_ARGS <arg>...]
  [DEPENDS <dependency>...]
  [QUIET_CLANG]
  [STRICT_FIXTURE])
```

| Argument | When to use it |
|---|---|
| `FILE_SET` | Select the [primary interfaces](#what-the-file-set-can-contain) to scan. |
| `REGISTRATION_MODULE` | Use a [shared registration target](#share-registration-code-across-executables). |
| `OUTPUT_DIR` | Choose a unique concrete directory per target. Multi-config builds add a directory per configuration. |
| `CLANG_ARGS` | Pass extra flags only to the code generator's Clang parser. |
| `DEPENDS` | Wait for targets or files such as generated headers. |
| `QUIET_CLANG` | Hide parser warnings and remarks. |
| `STRICT_FIXTURE` | Reject member tests on shared fixtures. |

For mock targets see the
[`gentest_add_mocks()` reference](mock_generation.md#gentest_add_mocks-reference).

### Module build performance

With an installed package, discovery can use the same compiled `gentest`
module as your tests. This requires a native build with matching Clang
versions, CMake 4.5 or later and single-config Ninja. Linux enables sharing
by default. On Windows with Clang, you can opt in when configuring your
project.

```bash
cmake -S . -B build -G Ninja -DGENTEST_CODEGEN_SHARE_MODULES=ON
```

For frequent edits to test declarations, you can instead enable a separate
discovery cache on Linux with Clang.
It adds work to the first build so the generator can reuse the compiled
`gentest` module. For interfaces that import only `gentest` and declare no
mocks, it can also reuse test and fixture discovery across edits.

```bash
cmake -S . -B build -G Ninja -DGENTEST_CODEGEN_REUSE_MODULES=ON
cmake --build build
```

The cache is off by default. Cleaning the build removes the cached results.

## Other build systems

This page uses CMake. Bazel (`gentest_attach_codegen_modules`,
`gentest_add_mocks_modules`) and Xmake (`kind = "modules"`) also support module
registration and module mocks; Bazel's module rules need Clang as the test
compiler. Meson supports header registration only. See
[Choosing a build system](buildsystems/downstream_consumers.md),
[Bazel](buildsystems/bazel.md) and [Xmake](buildsystems/xmake.md).

## Troubleshooting

| Symptom | What to check |
|---|---|
| Cannot import `gentest` | Check for `include/gentest/gentest.cppm` in the install prefix. If missing, [enable modules](#build-gentest-with-its-module-interfaces) and reinstall. Link `gentest::gentest`. |
| Scanner missing | Set `GENTEST_CODEGEN_CLANG_SCAN_DEPS` for codegen or `CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS` for the Clang build. See [host toolchains](buildsystems/host_toolchain_sysroots.md). |
| Clang reports a GNU extensions mismatch | Set `CMAKE_CXX_EXTENSIONS OFF` before creating the target. |
| Only codegen fails to import a module | Check that the host Clang accepts the flags in `compile_commands.json`. |
| GCC reports bad module data for a coroutine | [Move its body to an implementation unit](#coroutine-cases). |
