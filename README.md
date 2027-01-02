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
inline void emplace_one() {
    std::vector<int> values;
    values.emplace_back(1);
    EXPECT_EQ(values.size(), std::size_t{1});
}

// Test each combination of element type and container.
template <typename T, template <class...> class C>
[[using gentest: template(T, int, long), template(C, std::vector, std::list)]]
void emplace_matrix() {
    C<T> values;
    values.emplace_back(T{1});
    EXPECT_EQ(values.size(), std::size_t{1});
}

// Fixtures can be per-test, suite (this C++ namespace and its nested namespaces),
// or global (all namespaces when declared at global scope).
// Each call to gentest::run_all_tests() gets fresh suite and global fixtures.
// Pass --repeat=3 to the test binary to reuse them across three iterations.
struct [[gentest::fixture(suite)]] SharedValues {
    std::vector<int> values;
};

// This passes by default but wrongly assumes an empty vector. Try --shuffle or --repeat=3.
[[gentest::test]]
inline void emplace_assumes_empty_vector(SharedValues &shared) {
    shared.values.emplace_back(1);
    EXPECT_EQ(shared.values.size(), std::size_t{1});
}

[[gentest::test]]
inline void emplace_leaves_vector_nonempty(SharedValues &shared) {
    shared.values.emplace_back(2);
    EXPECT_GE(shared.values.size(), std::size_t{1});
}

} // namespace containers

namespace payments {

// The example defines shop::Checkout and shop::PaymentGateway in payment.hpp.
[[gentest::test]]
inline void payment_succeeds() {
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

The [mocking example](examples/05_mocking/) shows how to generate `public/payment_mocks.hpp`.

## Why gentest

- [Competitive build performance](#build-times).
- [Run one test with several inputs or types](docs/parameters.md).
- [Share setup across tests](docs/fixtures.md) by passing fixtures as parameters.
- [Generate mocks](docs/mock_generation.md) for virtual and non-virtual methods.
- [Measure performance](docs/benchmarks.md) and [check for crashes](docs/death_tests.md).
- [Write coroutine tests](docs/async.md) that wait for events, callbacks and deadlines.
- [Run one test in several processes](docs/team.md) that wait for each other,
  exchange values and crash.
- [Drop packets or cut UDP links](docs/udp_relay.md) on Linux, Windows and
  macOS, or test on a [private Linux network](docs/network_harness.md).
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

In both the equality and mixed suites, gentest with named modules rebuilt
fastest after an assertion edit. For these two suites, gentest built faster
from scratch with headers.

[Individual build times (CSV)](docs/images/build-times.csv)

### 5,000 equality tests

![Build time · 5,000 equality tests · C++23. Median seconds (min–max) over 7 builds per result. Rebuild after one assertion edit, then clean build. gentest (modules) 0.48 (0.48–0.51) and 4.51 (4.45–5.66). gentest (headers) 1.36 (1.34–1.50) and 2.68 (2.60–3.92). doctest (headers) 2.20 (2.13–2.43) and 2.42 (2.38–2.52). Catch2 (headers) 2.56 (2.50–3.12) and 2.74 (2.70–3.86). Boost.UT (modules) 2.56 (2.42–3.02) and 6.80 (6.45–8.57). Boost.UT (headers) 3.73 (3.54–4.55) and 5.74 (5.56–6.70). GoogleTest (headers) 7.30 (7.07–8.39) and 7.94 (7.82–10.22).](docs/images/framework-build-times.svg)

[Test implementations](scripts/bench_workloads/equality_suite/) · [Module setup](scripts/bench_frameworks.py) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-frameworks-with-headers-and-modules)

The gentest benchmarks keep test bodies in separate files so an assertion
edit skips registration.

<details>
<summary>C++20 headers only · Clean builds by suite size</summary>

Times in seconds over five builds. Each cell shows the median followed by the full range.

| Framework | 100 tests | 1,000 tests | 5,000 tests |
|---|---:|---:|---:|
| gentest | 1.37 (1.36–1.39) | 1.57 (1.56–1.59) | 2.55 (2.52–2.58) |
| doctest 2.5.3 | 0.15 (0.15–0.17) | 0.43 (0.42–0.45) | 1.88 (1.86–1.90) |
| Catch2 3.16.1 | 0.94 (0.93–0.95) | 1.26 (1.21–1.30) | 2.74 (2.72–2.75) |
| Boost.UT 2.3.1 | 1.84 (1.83–1.85) | 2.19 (2.16–2.20) | 4.00 (3.96–4.06) |
| GoogleTest 1.17.0 | 1.04 (1.02–1.05) | 2.19 (2.15–2.19) | 8.50 (8.47–8.53) |

This [separate comparison](docs/developer_build_measurements.md#compare-consumer-builds-with-prebuilt-tools)
used Clang 23, libstdc++ and eight Ninja jobs.
We used the installed gentest package with `assertions.h`. Clean builds
compiled the [equality tests](scripts/bench_workloads/equality_suite/) and
freshly generated registration files. The generator could reuse its cached
list of tests for unchanged headers.

</details>

### Mixed tests

This suite combines ordinary assertions, value and type parameters, fixtures,
string and container comparisons, exception checks and substring matchers.

![Build time · 288 mixed test executions · C++23. Median seconds (min–max) over 7 builds per result. Rebuild after one assertion edit, then clean build. gentest (modules) 0.69 (0.67–0.77) and 4.47 (4.26–5.40). doctest (headers) 1.05 (1.02–1.23) and 1.10 (1.06–1.81). Catch2 (headers) 1.34 (1.29–1.61) and 1.44 (1.37–2.31). gentest (headers) 1.57 (1.49–1.83) and 2.29 (2.25–3.43). Boost.UT (modules) 1.80 (1.71–2.04) and 5.90 (5.51–6.82). GoogleTest (headers) 2.78 (2.61–3.13) and 2.89 (2.81–4.32). Boost.UT (headers) 3.57 (3.10–3.65) and 5.02 (4.90–6.22).](docs/images/mixed-build-times.svg)

[Test implementations](scripts/bench_workloads/mixed_suite/) · [Module setup](scripts/bench_frameworks.py) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-frameworks-with-headers-and-modules)

### Adding one test case

Each suite gains one integer equality test in an existing source file.
In gentest, adding its declaration to a header or module interface also
triggers test discovery and code generation.

![Rebuild time after adding one test case · C++23. Median seconds (min–max) over 7 rebuilds per result. 5,000 → 5,001 equality tests, then 288 → 289 mixed test executions. gentest (modules) 1.59 (1.55–2.50) and 1.30 (1.24–1.96). gentest (headers) 1.73 (1.64–2.03) and 1.81 (1.72–2.88). doctest (headers) 2.28 (2.21–2.82) and 1.08 (1.03–1.84). Boost.UT (modules) 2.70 (2.49–3.63) and 1.87 (1.79–2.38). Catch2 (headers) 2.70 (2.55–4.47) and 1.47 (1.32–2.67). Boost.UT (headers) 3.88 (3.59–6.53) and 3.33 (3.14–4.56). GoogleTest (headers) 7.65 (7.14–10.68) and 2.80 (2.70–5.01).](docs/images/add-case-times.svg)

This separate run used Clang 23 and libc++ on a shared Linux machine.
Compare frameworks within this figure, since system load varied between runs.

[Individual rebuild times (CSV)](docs/images/add-case-times.csv) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-frameworks-with-headers-and-modules)

### Editing multiple files in a gentest suite

This suite includes fixtures, coroutines, matchers, benchmarks and jitter tests.
Switching from headers to named modules cut clean build time by more than half.

![Build time · 336 gentest cases · C++23. Median seconds (min–max) over 3 builds per result. Modules with import std, then headers. Edit one test body 1.16 (1.14–1.20) and 2.35 (2.34–2.35). Edit one test body per file 3.10 (3.10–3.15) and 6.98 (6.96–6.99). Rename one test 1.88 (1.82–1.91) and 4.51 (4.48–4.52). Clean build 8.26 (8.23–8.30) and 17.34 (17.31–17.34).](docs/images/module-build-times.svg)

[Test implementations](scripts/bench_workloads/native_suite/) · [Reproduce benchmark](docs/developer_build_measurements.md#compare-headers-named-modules-and-import-std)

## Documentation

[Write tests](docs/writing_tests.md) · [Check values](docs/assertions.md) ·
[Debug a failure](docs/runner_workflows.md) · [Browse all guides](docs/index.md)

Release notes are in [CHANGELOG.md](CHANGELOG.md), and removed or deprecated
features with their replacements are in [DEPRECATIONS.md](DEPRECATIONS.md).

## Examples

Start with a [single header](examples/00_hello),
[separate source files](examples/01_hello_source_file) or a [named module](examples/10_hello_modules).
The [examples guide](examples/README.md) runs them all and lists them in learning
order, with projects for Meson, Xmake and Bazel.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) covers building this repository, tests,
lint, static analysis, coverage, CI and pull requests.

## License

gentest is licensed under the [Boost Software License 1.0](LICENSE). Release
archives, their signatures, and the optional CPS and SBOM metadata are
described in [Packaging](docs/packaging.md).
