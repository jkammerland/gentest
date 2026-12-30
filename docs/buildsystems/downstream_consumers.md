# Choosing a build system

Use your project's existing build system for [tests declared in headers](../writing_tests.md).
All four integrations generate registrations for those tests. If you're starting
a project, the [CMake quick start](../../README.md#quick-start) takes you from
two source files to a runnable test.

| Build system | Add gentest to your project | Run a suite |
| --- | --- | --- |
| [CMake](#cmake) | Install gentest and call `find_package(gentest CONFIG REQUIRED)`, or include its source tree. | `ctest --test-dir build` |
| [Meson](meson.md#quick-start) | Put the source in `subprojects/gentest` and build the code generator separately. | `meson test -C build` |
| [Xmake](xmake.md#quick-start) | Load `share/gentest/xmake/gentest.lua` from an installation. | `xmake run my_tests` |
| [Bazel](bazel.md#quick-start) | Add the source as a Bzlmod dependency and select an exec toolchain. | `bazel test //:my_tests` |

The [examples](../../examples/README.md#other-build-systems) include a small
project for each of the four.

## What each build system supports

- **Named modules.** Use [CMake with Ninja](../modules.md#requirements),
  [Xmake with Clang](xmake.md#named-modules) or
  [Bazel with Clang](bazel.md#named-modules). Meson supports headers only.
- **Generated mocks.** All four support [gentest mocks](../mock_generation.md).
  Choose CMake for the gMock or Trompeloeil backends. Meson and Bazel accept
  one mock definitions header per mock target.
- **Individual cases.** [CTest discovery](../discover_tests.md) registers
  each case separately. With the other integrations, pass
  [runner options](../command_line.md) such as `--run=demo/addition` to the
  executable to select a case.
- **Death tests.** CTest discovers these automatically. Register each case
  explicitly with [Meson](meson.md#death-tests), [Xmake](xmake.md#death-tests)
  or [Bazel](bazel.md#death-tests).

## What every build needs

For annotated tests, build `gentest_codegen` for the machine that runs the
build. Match the gentest version you link into the tests. Building the
generator requires LLVM/Clang 19 or newer. Running it requires a host Clang
executable and, for modules, `clang-scan-deps`.

If the tests run on another machine, start with the
[Arm Linux example](host_toolchain_sysroots.md#cross-compile-a-cmake-project).
It shows how to separate the host tools from the target libraries.

## Settings by build system

Use these settings to add a test or a mock to an existing project.

| Guide | Register tests | Generate mocks |
| --- | --- | --- |
| [CMake](#cmake) | `gentest_attach_codegen()` | `gentest_add_mocks()`, then `gentest_link_mocks()` |
| [Meson](meson.md#test-executables) | `gentest_suites` | `gentest_mocks` |
| [Xmake](xmake.md#test-targets) | `gentest_attach_codegen({...})` | `gentest_add_mocks({...})` |
| [Bazel](bazel.md#rules) | `gentest_attach_codegen()` | `gentest_add_mocks()` |

If you already have a host generator, select it here. For Clang and scanner
settings, see [Host tools](host_toolchain_sysroots.md#set-the-host-clang).

| Build system | Select the generator | Extra arguments for parsing |
| --- | --- | --- |
| CMake | `GENTEST_CODEGEN_EXECUTABLE` or `GENTEST_CODEGEN_TARGET` | `CLANG_ARGS` on a test or mock target |
| Meson | [`codegen_path`](meson.md#gentests-meson-options) | `clang_args` for codegen only |
| Xmake | [`codegen.exe`](xmake.md#choosing-the-tools) or `GENTEST_CODEGEN` | `clang_args` for codegen and compilation |
| Bazel | [`codegen` label of the exec toolchain](bazel.md#exec-toolchain-contract) | `clang_args` for codegen and compilation |

## CMake

Use Ninja or Ninja Multi-Config. Install gentest on
[Linux](../install/linux.md), [macOS](../install/macos.md) or
[Windows](../install/windows.md). For an existing C++20 executable that
already includes its annotated test headers, add the following to
`CMakeLists.txt` after defining `my_tests`.

```cmake
include(CTest)
find_package(gentest CONFIG REQUIRED)
target_link_libraries(my_tests PRIVATE gentest::gentest_main)
gentest_attach_codegen(my_tests)
gentest_discover_tests(my_tests)
```

If you supply [your own main](../runner_api.md), link
`gentest::gentest` instead of `gentest::gentest_main`.
For named modules, follow the
[module guide](../modules.md).

Point CMake at the install prefix. The package requires the exact fmt
version used to build gentest. When gentest fetches fmt it installs both
into the same prefix. For a separate fmt install, also set `fmt_DIR` to
the directory containing its CMake package.

```bash
cmake -S . \
  -B build \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest
cmake --build build
ctest --test-dir build \
  --output-on-failure
```

### Use a source checkout

To build the generator with your project, replace the `find_package()`
line with the following. Alternatively, set `GENTEST_CODEGEN_EXECUTABLE`
to a host tool you already built and omit the first line.

```cmake
set(GENTEST_BUILD_CODEGEN ON)
add_subdirectory(gentest)
```

Use one copy of gentest per configure. If a nested dependency calls
`find_package(gentest)`, `add_subdirectory()` alone does not redirect that
lookup. Use a package redirect such as FetchContent's
`OVERRIDE_FIND_PACKAGE` to share the source copy.

### Tests that depend on an optional header

If a test should appear when you add `optional.hpp`, let CMake track the
file. A C++ `__has_include` check alone can leave Ninja unaware that the
file appeared. This example assumes both headers sit beside `CMakeLists.txt`.
Add this before `gentest_attach_codegen(my_tests)`.

```cmake
file(GLOB optional_header LIST_DIRECTORIES false CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/optional.hpp")
if(optional_header)
    target_compile_definitions(my_tests PRIVATE HAVE_OPTIONAL)
endif()
```

If `optional.hpp` declares `optional_feature_available()`, guard both
the include and its test in your test header.

```cpp
#include "gentest/test.h"

#ifdef HAVE_OPTIONAL
#include "optional.hpp" // Your header declares optional_feature_available().

[[gentest::test]]
inline void optional_feature() {
    gentest::expect(optional_feature_available());
}
#endif
```

CMake checks that path on each build. Adding or removing the header
updates the definition for both discovery and compilation.
