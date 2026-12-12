# Host toolchains and cross-compiling

For a native build, start with your [build system's guide](downstream_consumers.md).
If code generation picks the wrong compiler, [set the host Clang](#set-the-host-clang).
For a cross build, keep two sets of tools separate.

## Two compilers

| Where it runs | What you need | What it does |
| --- | --- | --- |
| Build machine | `gentest_codegen`, host Clang and, for modules, `clang-scan-deps` | Read test declarations using the target's headers and flags. |
| Build machine | Your target compiler, such as `aarch64-linux-gnu-g++` | Compile the runtime, tests and generated registrations for the target. |
| Target or emulator | Your test executable and its shared libraries | List and run the compiled tests. |

Start with [CMake and QEMU](#cross-compile-a-cmake-project),
[QNX](#qnx-toolchains) or [Meson, Xmake and Bazel](#cross-compile-with-meson-xmake-or-bazel).

## Cross-compile a CMake project

Build an Arm Linux executable on x86-64 Linux, then run it under QEMU.
Start in your project directory with a gentest checkout in `gentest/`.
On Ubuntu, install the cross compiler and emulator alongside the
[native build prerequisites](../install/linux.md).

```bash
sudo apt install g++-aarch64-linux-gnu qemu-user
```

### Build gentest_codegen for the build machine

Use the same gentest version for both builds. If you have a matching
native installation, set `host_tools` to its `bin` directory and skip the
host build. Otherwise run the preset in a subshell so the remaining
commands still run from your project directory.

```bash
(
  cd gentest &&
  cmake --workflow \
    --preset=host-codegen
)
host_tools="$PWD/gentest/build/host-codegen/tools"
```

This directory contains `gentest_codegen` and the death-test supervisor
`gentest_supervise`.

### Build gentest for the target

Create `toolchains/aarch64-linux-gnu.cmake`.

```cmake
# toolchains/aarch64-linux-gnu.cmake
set(CMAKE_SYSTEM_NAME Linux)
set(CMAKE_SYSTEM_PROCESSOR aarch64)

set(CMAKE_C_COMPILER aarch64-linux-gnu-gcc)
set(CMAKE_CXX_COMPILER aarch64-linux-gnu-g++)
# GCC ignores these. gentest passes them to codegen as --target.
set(CMAKE_C_COMPILER_TARGET aarch64-linux-gnu)
set(CMAKE_CXX_COMPILER_TARGET aarch64-linux-gnu)

# Look for target libraries and packages only under the target roots.
list(APPEND CMAKE_FIND_ROOT_PATH /usr/aarch64-linux-gnu)
set(CMAKE_FIND_ROOT_PATH_MODE_PROGRAM NEVER)
set(CMAKE_FIND_ROOT_PATH_MODE_LIBRARY ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_INCLUDE ONLY)
set(CMAKE_FIND_ROOT_PATH_MODE_PACKAGE ONLY)

# Lets the build and CTest run aarch64 executables on this machine.
set(CMAKE_CROSSCOMPILING_EMULATOR qemu-aarch64 -L /usr/aarch64-linux-gnu)
```

Install the Arm runtime into its own prefix. Keep using the same shell for the next step.

```bash
toolchain="$PWD/toolchains/aarch64-linux-gnu.cmake"
target_prefix="$HOME/.local/gentest-aarch64"
cmake -S gentest \
  -B gentest-aarch64-build \
  -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$toolchain" \
  -Dgentest_INSTALL=ON \
  -DCMAKE_INSTALL_PREFIX="$target_prefix"
cmake --build gentest-aarch64-build
cmake --install gentest-aarch64-build
```

Cross builds leave `GENTEST_BUILD_CODEGEN` off by default.
If CMake finds no fmt package for the target, the gentest build fetches fmt and
installs it into the same prefix.

### Build and run your tests

In your project directory, create `CMakeLists.txt`.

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

Add one test in `cases.hpp`.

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

Configure with the same toolchain file. Add the target prefix to
`CMAKE_FIND_ROOT_PATH` so `find_package()` finds gentest and fmt there, and
pass the host code generator:

```bash
cmake -S . \
  -B build-aarch64 \
  -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$toolchain" \
  -DCMAKE_FIND_ROOT_PATH="$target_prefix" \
  -DGENTEST_CODEGEN_EXECUTABLE="$host_tools/gentest_codegen" \
  -DGENTEST_CODEGEN_HOST_CLANG=/usr/lib/llvm-23/bin/clang++
cmake --build build-aarch64
ctest --test-dir build-aarch64 \
  --output-on-failure
```

CTest should report `demo/addition` as passed. The toolchain file sets
`CMAKE_CROSSCOMPILING_EMULATOR`, so both discovery and CTest invoke QEMU.
To defer discovery until you run CTest, use
[`DISCOVERY_MODE PRE_TEST`](../discover_tests.md#discovery-modes).

### What CMake passes to codegen

CMake forwards the compile commands and target include directories. Check
these toolchain settings before adding flags to individual targets.

| CMake setting | What codegen receives |
| --- | --- |
| `CMAKE_CXX_COMPILER_TARGET` or `CMAKE_C_COMPILER_TARGET` | `--target`, including for GCC cross compilers |
| `CMAKE_SYSROOT` | `--sysroot` |
| Cross compiler location | `--gcc-toolchain` derived from the compiler prefix |
| `GENTEST_CODEGEN_DEFAULT_CLANG_ARGS` | Common parser flags for all targets |
| `CLANG_ARGS` on a test or mock target | Final overrides for that target |

For example, the Arm toolchain above already supplies the target triple.
Only add `--target` to `CLANG_ARGS` if you need to override it.

### Use an imported target for the code generator

Instead of a path, you can name an imported executable target in
`GENTEST_CODEGEN_TARGET`. Set it before `gentest_attach_codegen()`:

```cmake
add_executable(host_gentest_codegen IMPORTED)
set_target_properties(host_gentest_codegen PROPERTIES
    IMPORTED_LOCATION /opt/gentest-host/bin/gentest_codegen)
set(GENTEST_CODEGEN_TARGET host_gentest_codegen)
```



## QNX toolchains

Check whether host Clang accepts the target flags from your QNX toolchain.
For Arm64, QNX SDP 8 uses the `q++` variant `gcc_ntoaarch64le`.
Setting `CMAKE_CXX_COMPILER_TARGET` to that value exposes two incompatible
arguments to Clang 23.

- CMake forwards `--target=gcc_ntoaarch64le`.
- The compile command also contains `-Vgcc_ntoaarch64le`.

Overriding the target triple alone leaves the second error in place.

See [CMake's QNX toolchain example](https://cmake.org/cmake/help/latest/manual/cmake-toolchains.7.html#cross-compiling-for-qnx)
and [QNX's compiler example](https://www.qnx.com/developers/docs/qnxeverywhere/com.qnx.doc.qpg/topic/port_No_build_system.html).

If the binary can run only on the device, omit `gentest_discover_tests()`
from the example above. Deploy `my_tests` and its shared libraries to the
device and run `./my_tests --run=demo/addition` there.

## How codegen finds the host Clang

For a reproducible build, select the driver from the LLVM installation
used to build `gentest_codegen`. Without a Bazel exec toolchain, codegen
looks for Clang in this order.

1. An explicit `--host-clang` passed by the build integration.
2. `GENTEST_CODEGEN_HOST_CLANG` in the environment when codegen runs.
3. An explicit Clang path in the source's compile command.
4. A Clang driver named by `CXX`, then `CC`.
5. Clang on `PATH`. Unix lookup prefers `clang++-<N>`, where `<N>` is the
   LLVM major used to build the generator. Windows checks unversioned
   drivers first.

Use a driver name such as `clang++`, `clang++-23` or `clang-cl.exe`.
A launcher or a generic `c++` alias can cause codegen to ignore the setting.

## Set the host Clang

| Build system | Setting |
| --- | --- |
| CMake | `-DGENTEST_CODEGEN_HOST_CLANG=<path>`. gentest passes it to every codegen command as `--host-clang`. |
| Meson | The `codegen_host_clang` option of the gentest subproject, as an absolute path. See [Meson](meson.md). |
| Xmake | `codegen = { clang = ... }` in `gentest_configure()`, or the `GENTEST_CODEGEN_HOST_CLANG` environment variable. See [Xmake](xmake.md). |
| Bazel | The `clang` label of your `gentest_codegen_toolchain`, or `GENTEST_BAZEL_LOCAL_CLANG` for the local fallback; Bazel ignores `GENTEST_CODEGEN_HOST_CLANG`. See [Bazel](bazel.md#exec-toolchain-contract). |

For example, pin the host compiler when your CMake project uses GCC.

```bash
cmake -S . \
  -B build \
  -G Ninja \
  -DGENTEST_CODEGEN_HOST_CLANG=/usr/lib/llvm-23/bin/clang++
```

## Find clang-scan-deps

For [named modules](../modules.md#requirements), install the scanner from
the same LLVM distribution as host Clang. To select a scanner explicitly,
use the setting for your build system.

| Build system | Setting |
| --- | --- |
| CMake | `-DGENTEST_CODEGEN_CLANG_SCAN_DEPS=/usr/lib/llvm-23/bin/clang-scan-deps` |
| Xmake | `codegen.scan_deps` or `GENTEST_CODEGEN_CLANG_SCAN_DEPS` |
| Bazel | `clang_scan_deps` on the exec toolchain, or `GENTEST_BAZEL_LOCAL_CLANG_SCAN_DEPS` for the local fallback |

CMake checks the configured scanner, then the compiler's scanner, adjacent LLVM tools and `PATH`.

## Cross-compile with Meson, Xmake or Bazel

Build the runtime for the target. Configure the integration to run a host
`gentest_codegen` with the target compiler flags.

### Meson

Your cross file picks the compiler for your tests and gentest's runtime, but
codegen doesn't see it. Repeat the target flags in the `clang_args` of each
`gentest_textual_suites` and `gentest_textual_mocks` entry, and point
`codegen_path` at a `gentest_codegen` built for the build machine:

```meson
gentest_sp = subproject(
  'gentest',
  default_options: [
    'build_self_tests=false',
    'codegen_path=/opt/gentest-host/bin/gentest_codegen',
    'codegen_host_clang=/usr/lib/llvm-23/bin/clang++',
  ],
)

gentest_textual_suites = [
  {
    'name': 'my_tests',
    'declaration_headers': ['tests/cases.hpp'],
    'source_includes': ['tests'],
    'clang_args': [
      '--target=aarch64-linux-gnu',
      '--sysroot=/opt/sysroots/aarch64-linux-gnu',
    ],
  },
]

subdir('subprojects/gentest/meson/textual')
```

### Xmake

Codegen gets `gentest_common_cxxflags` and each call's `clang_args`. Both also
go to the compiler, so put the target flags there. Point `gentest_root` at a
gentest install built for the target and `codegen.exe` at a `gentest_codegen`
built for the build machine:

```lua
gentest_configure({
    project_root = os.projectdir(),
    gentest_root = "/opt/gentest-aarch64",
    incdirs = {"tests"},
    gentest_common_defines = {},
    gentest_common_cxxflags = {
        "--target=aarch64-linux-gnu",
        "--sysroot=/opt/sysroots/aarch64-linux-gnu",
    },
    codegen = {
        exe = "/opt/gentest-host/bin/gentest_codegen",
        clang = "/usr/lib/llvm-23/bin/clang++",
    },
})
```

Select the target compiler with `xmake f` as usual. [Xmake](xmake.md) covers
the remaining keys, named modules and the macOS `--sdk` setting.

### Bazel

Bazel takes codegen's tools from the exec-platform `gentest_codegen_toolchain`,
never from the target C++ toolchain, so a cross build runs codegen on the build
machine without extra settings (see the
[exec toolchain contract](bazel.md#exec-toolchain-contract)). Codegen actions
don't see your C++ toolchain's flags; pass target-specific flags or macros with
`clang_args` or `defines`. Both also go to the compiler, so use flags that your
target compiler accepts.

## Sysroots without cross-compiling

A native CMake build that sets `CMAKE_SYSROOT` needs nothing else: the compile
commands carry `--sysroot`, and codegen reads them. With Meson, Xmake or Bazel,
pass `--sysroot` to codegen as in the cross examples above.

On macOS, when neither the compile command nor the extra Clang arguments name
a sysroot (`-isysroot` or `--sysroot`), codegen adds `-isysroot` with the SDK
from the `SDKROOT` environment variable, or else from
`xcrun --sdk macosx --show-sdk-path`. Bazel's codegen actions get `SDKROOT`
from the toolchain's `macos_sdk_root`.

## Troubleshooting

To inspect the host driver, resource directory and target flags, enable
parse logging for a build that runs codegen.

```bash
GENTEST_CODEGEN_LOG_PARSE_COMMANDS=1 cmake --build build-aarch64
```

If parsing fails in a standard header, look for the target triple, sysroot
and include paths in the output. For GCC cross builds, check
`CMAKE_CXX_COMPILER_TARGET` in the toolchain file. For other build systems,
[pass the target flags explicitly](#cross-compile-with-meson-xmake-or-bazel).
