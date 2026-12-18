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

// Test each combination of element type and container.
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

- [Competitive build performance](#build-times).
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

gentest keeps rebuilds fast, even in large test suites. In both framework
comparisons, gentest with named modules rebuilt fastest after an assertion
edit. For these two suites, gentest built faster from scratch with headers.

### 5,000 equality tests

![C++23 · 5,000 equality tests. Median seconds for one assertion edit and a clean build. gentest (modules) 0.48 and 6.97, gentest (headers) 1.33 and 2.85, doctest (headers) 2.17 and 2.40, Boost.UT (modules) 2.41 and 6.51, Catch2 (headers) 2.48 and 2.71, Boost.UT (headers) 3.55 and 5.55, GoogleTest (headers) 6.99 and 7.83.](docs/images/framework-build-times.svg)

[Test implementations](scripts/bench_case_layout_scale.py#L91-L180) · [Module setup](scripts/bench_frameworks.py) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-frameworks-with-headers-and-modules)

To keep registration out of everyday rebuilds, put test bodies in
[separate source files](examples/declaration_headers/) or
[module implementation units](docs/modules.md).

<details>
<summary>C++20 headers only · Clean builds by suite size</summary>

| Tests | gentest | doctest 2.5.3 | Catch2 3.16.1 | Boost.UT 2.3.1 | GoogleTest 1.17.0 |
|---|---:|---:|---:|---:|---:|
| 100 | 1.41 s | 0.17 s | 0.96 s | 1.90 s | 1.05 s |
| 1,000 | 1.62 s | 0.45 s | 1.26 s | 2.23 s | 2.21 s |
| 5,000 | 2.70 s | 1.90 s | 2.77 s | 4.06 s | 8.77 s |

This [separate comparison](docs/developer_build_measurements.md#compare-consumer-builds-with-prebuilt-tools)
used eight source files and libstdc++.
gentest used `assertions.h`. Each clean build compiled the eight test files
and eight freshly generated registration files. The generator could reuse
its cached list of tests for unchanged headers.

</details>

### Mixed tests

This suite combines ordinary assertions, value and type parameters, fixtures,
string and container comparisons, exception checks and substring matchers.

![C++23 · 288 mixed test executions. Median seconds for one assertion edit and a clean build. gentest (modules) 0.66 and 6.14, doctest (headers) 1.01 and 1.07, Catch2 (headers) 1.30 and 1.37, gentest (headers) 1.50 and 2.26, Boost.UT (modules) 1.72 and 5.56, GoogleTest (headers) 2.65 and 2.78, Boost.UT (headers) 3.12 and 4.90.](docs/images/mixed-build-times.svg)

[Test implementations](scripts/bench_workloads/mixed_suite/) · [Module setup](scripts/bench_frameworks.py) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-frameworks-with-headers-and-modules)

### Editing multiple files in a gentest suite

How much do modules help when you edit more than one file? This gentest
suite includes fixtures, coroutines, matchers, benchmarks and jitter tests.

![C++23, 336 gentest cases. Named modules with import std versus headers, in seconds. One edit 1.18 vs 2.38, all files 3.16 vs 6.96, rename 4.35 vs 4.58, clean build 13.88 vs 17.64.](docs/images/module-build-times.svg)

[Test implementation](scripts/bench_workloads/native_suite/definitions.in) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-headers-named-modules-and-import-std)

Both layouts keep test bodies separate from declarations. See the
[module example](examples/hello_modules) and [setup guide](docs/modules.md).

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
