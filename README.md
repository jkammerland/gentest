# gentest

[![CI](https://github.com/jkammerland/gentest/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/jkammerland/gentest/actions/workflows/ci.yml)

gentest is a C++20 test framework. Tests are plain functions marked with
standard C++ attributes. At build time a Clang-based tool, `gentest_codegen`,
reads the attributes and writes the registration code.

```cpp
#include "gentest/test.h"
#include <vector>

[[gentest::test]]
inline void starts_empty() {
    const std::vector<int> values;
    gentest::asserts::EXPECT_TRUE(values.empty());
}
```

## Why gentest

- [Run one test with several inputs or types](docs/parameters.md).
- [Share setup across tests](docs/fixtures.md) by passing fixtures as parameters.
- [Generate mocks](docs/mock_generation.md) for virtual and non-virtual methods.
- [Measure performance](docs/benchmarks.md) and [check for crashes](docs/death_tests.md).
- [Write coroutine tests](docs/async.md) with experimental async support.
- [Publish results](docs/reports.md) to JUnit, Allure or GitHub Actions.

## Requirements

- A C++20 compiler such as Clang, GCC, MSVC or AppleClang.
- LLVM/Clang 19 or newer on the build machine for code generation.
- CMake 3.31 or newer, or
  [Meson, Xmake or Bazel](docs/buildsystems/downstream_consumers.md).

For named modules, see the [module requirements](docs/modules.md#requirements).

## Quick start

Install gentest from source on [Linux](docs/install/linux.md),
[macOS](docs/install/macos.md) or [Windows](docs/install/windows.md).
To build for another machine, start with [Cross-compiling](#cross-compiling).
For a native build, create these two files in a new directory.

`CMakeLists.txt`:

```cmake
cmake_minimum_required(VERSION 3.31)
project(my_tests LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(my_tests cases.hpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_link_libraries(my_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(my_tests)
gentest_discover_tests(my_tests)
```

`cases.hpp`:

```cpp
#pragma once

#include "gentest/test.h"

using namespace gentest::asserts;

namespace demo {

[[gentest::test]]
inline void addition() {
    EXPECT_EQ(2 + 2, 4);
}

} // namespace demo
```

Set the install prefix to the directory containing gentest's `bin` and
`include` directories.

> [!NOTE]
> On Windows, use the [configure command for your compiler](docs/install/windows.md#write-your-first-test-project).

```bash
cmake -S . \
    -B build \
    -G Ninja \
    -DCMAKE_PREFIX_PATH=/path/to/gentest/install
cmake --build build
ctest --test-dir build \
    --output-on-failure
```

To [run a single test](docs/test_selection.md) directly, use its namespace and function name.

```bash
./build/my_tests --run=demo/addition
```

### Cross-compiling

Run `gentest_codegen` on the build machine and compile the runtime and your
tests with the target toolchain. The [Arm Linux walkthrough](docs/buildsystems/host_toolchain_sysroots.md#cross-compile-a-cmake-project)
runs the tests under QEMU. See also [QNX toolchains](docs/buildsystems/host_toolchain_sysroots.md#qnx-toolchains).

## Named modules

You can export test cases from a C++ module. The [module example](examples/hello_modules)
uses `import gentest;`. See [Named modules](docs/modules.md) for setup.

## Documentation

[Write tests](docs/writing_tests.md) · [Check values](docs/assertions.md) ·
[Debug a failure](docs/runner_workflows.md) · [Browse all guides](docs/index.md)

Release notes are in [CHANGELOG.md](CHANGELOG.md), and removed or deprecated
features with their replacements are in [DEPRECATIONS.md](DEPRECATIONS.md).

## Examples

Start with a [single header](examples/hello_header_only),
[separate source files](examples/hello) or a [named module](examples/hello_modules).
Browse [examples by task](examples/README.md#feature-examples).

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) covers building this repository, tests,
lint, static analysis, coverage, CI and pull requests.

## License

gentest is licensed under the [Boost Software License 1.0](LICENSE). Release
archives, their signatures, and the optional CPS and SBOM metadata are
described in [Packaging](docs/packaging.md).
