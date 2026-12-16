# gentest

[![CI](https://github.com/jkammerland/gentest/actions/workflows/ci.yml/badge.svg?branch=master)](https://github.com/jkammerland/gentest/actions/workflows/ci.yml)

gentest is a C++20 test framework. Mark plain functions with C++ attributes.

```cpp
#include "gentest/bench_util.h"
#include "gentest/test.h"
#include "public/payment_mocks.hpp"

#include <cmath>
#include <cstddef>
#include <list>
#include <numbers>
#include <vector>

using namespace gentest::asserts;

namespace containers {

[[gentest::test]]
inline void starts_empty() {
    const std::vector<int> values;
    EXPECT_TRUE(values.empty());
}

// Two template axes in one attribute list: four cases (int or long, vector or list).
template <typename T, template <class...> class C>
[[using gentest: template(T, int, long), template(C, std::vector, std::list)]]
void emplace_matrix() {
    C<T> values;
    values.emplace_back(T{1});
    EXPECT_EQ(values.size(), std::size_t{1});
}

} // namespace containers

namespace payments {

[[gentest::test("payment_succeeds")]]
inline void paymentSucceeds() {
    shop::mocks::PaymentGatewayMock gateway;
    gentest::expect(gateway, &shop::PaymentGateway::charge).times(1).with(250).returns(true);

    shop::Checkout checkout(gateway);
    EXPECT_TRUE(checkout.pay(250));
}

} // namespace payments

namespace trig {

struct SineInput {
    double angle = 0.0;

    double nextAngle() {
        constexpr double full_turn = 2.0 * std::numbers::pi;
        angle += 0.01;
        if (angle >= full_turn) {
            angle -= full_turn;
        }
        return angle;
    }
};

[[gentest::bench("sine_throughput")]]
inline void sineThroughput(SineInput &input) {
    gentest::doNotOptimizeAway(std::sin(input.nextAngle()));
}

[[gentest::jitter("sine_latency")]]
inline void sineLatency(SineInput &input) {
    gentest::doNotOptimizeAway(std::sin(input.nextAngle()));
}

} // namespace trig
```

The [mocking example](examples/mocking/) shows how to generate `public/payment_mocks.hpp`.

## Why gentest

- [Speed up rebuilds](#build-times) by scanning only test declarations.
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
For a native build, create these two files in a new directory. At build time,
`gentest_codegen` reads the attributes and generates the test registration code.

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

[[using gentest: test, tag("fast")]]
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

```bash
./build/my_tests                               # run every case except death tests
./build/my_tests --list                        # list cases with their tags and metadata
./build/my_tests --run=demo/addition           # run one case by full name or unique suffix
./build/my_tests --filter='demo/*' --tag=fast  # select by name pattern and tag
./build/my_tests --junit=junit.xml             # also write a JUnit report
./build/my_tests --help                        # show every option
```

See [Test selection](docs/test_selection.md) and [Command-line options](docs/command_line.md).

### Cross-compiling

Run `gentest_codegen` on the build machine and compile the runtime and your
tests with the target toolchain. The [Arm Linux walkthrough](docs/buildsystems/host_toolchain_sysroots.md#cross-compile-a-cmake-project)
runs the tests under QEMU. See also [QNX toolchains](docs/buildsystems/host_toolchain_sysroots.md#qnx-toolchains).

## Build times

We measured two workloads on Linux with Clang 23 and eight Ninja jobs.
We prebuilt the tools and libraries and used no precompiled headers.
Times include registration and linking and show the median of three Release builds.

### C++20 with headers

After we edited one assertion in a 5,000-test suite, the rebuild took
**1.14 seconds** with gentest, **1.67** with doctest and **7.52** with
GoogleTest.

[Separate the declarations from the test bodies](examples/declaration_headers/)
and scan only the declarations. After an assertion edit, Ninja recompiles
one file and relinks without running the generator.

For a clean build of the same suite, gentest took **69% less time than
GoogleTest**. GoogleTest was quicker at 100 tests. doctest had the shortest
clean builds at all three sizes.

| Clean build | gentest | GoogleTest 1.17.0 | doctest 2.5.3 |
|---|---:|---:|---:|
| 100 tests | 1.41 s | 1.03 s | 0.16 s |
| 1,000 tests | 1.60 s | 2.18 s | 0.43 s |
| 5,000 tests | 2.63 s | 8.51 s | 1.90 s |

Each suite split simple integer equality tests across eight source files.
gentest used `assertions.h` and compiled eight generated registration files.
[Reproduce the framework comparison](docs/developer_build_measurements.md#compare-consumer-builds-with-prebuilt-tools).

### C++23 with headers and modules

We also built a separate gentest suite with and without named modules.
After we edited one test body, the rebuild took **51% less time** with
modules and `import std` than with headers.
Both layouts built the same 336 cases, including parameterized tests,
fixtures, coroutine tests, matchers, benchmarks and jitter measurements.

| Build | Headers | Modules with `import std` |
|---|---:|---:|
| Clean build | 17.64 s | 13.88 s |
| Edit one test body | 2.38 s | 1.18 s |
| Edit all 24 implementation files | 6.96 s | 3.16 s |
| Rename one test | 4.58 s | 4.35 s |

Both layouts keep test bodies separate from declarations. See the
[module example](examples/hello_modules) and [setup guide](docs/modules.md).
[Reproduce the module comparison](docs/developer_build_measurements.md#compare-headers-named-modules-and-import-std).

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
