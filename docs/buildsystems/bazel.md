# Bazel

The Bzlmod rules in `@gentest//bazel:defs.bzl` use
[header registration](../writing_tests.md) by default. For
[named modules](#named-modules), use the rules ending in `_modules`.

## Quick start

For a local build on Linux or macOS, install Bazel 9, Clang, CMake and the
[LLVM/Clang development packages](../install/linux.md). Bazel builds the
generator on first use. For Windows, remote execution or cached code
generation, [register a packaged toolchain](#exec-toolchain-contract).

Clone gentest beside your project. Run the commands from your project root.

```bash
git clone https://github.com/jkammerland/gentest.git ../gentest
```

`MODULE.bazel`:

```starlark
module(name = "my_tests")

bazel_dep(name = "gentest", version = "2.8.0")

local_path_override(
    module_name = "gentest",
    path = "../gentest",
)
```

`BUILD.bazel`:

```starlark
load("@gentest//bazel:defs.bzl", "gentest_attach_codegen")

gentest_attach_codegen(
    name = "my_tests",
    source_hdrs = ["tests/cases.hpp"],
)
```

`tests/cases.hpp`:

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

Run the suite and list its cases.

```bash
export GENTEST_BAZEL_LOCAL_CLANG=/usr/lib/llvm-23/bin/clang++
bazel test \
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG \
  //:my_tests
bazel run \
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG \
  //:my_tests \
  -- \
  --list
```

On macOS, also name the SDK:

```bash
export GENTEST_BAZEL_LOCAL_CLANG=/opt/homebrew/opt/llvm/bin/clang++
export GENTEST_BAZEL_LOCAL_SDKROOT="$(xcrun --show-sdk-path)"
bazel test \
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG \
  --repo_env=GENTEST_BAZEL_LOCAL_SDKROOT \
  //:my_tests
```

`gentest_attach_codegen` creates a `cc_test`, so `bazel test` runs all
of its cases in one process. Use `bazel run` to pass runner options such as
`--list` or `--run=demo/addition` (see [Command-line options](../command_line.md)).

If the generator build can't find LLVM, forward its CMake package paths
to the host build. Adjust the prefix for your installation.

```bash
export LLVM_DIR=/usr/lib/llvm-23/lib/cmake/llvm
export Clang_DIR=/usr/lib/llvm-23/lib/cmake/clang
bazel test \
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG \
  --host_action_env=LLVM_DIR \
  --host_action_env=Clang_DIR \
  //:my_tests
```

## Standalone process libraries

On Linux, macOS and Windows, add `@gentest//:gentest_process` to a
C++20 target's `deps` to [own child processes](../process.md).
To [lose, delay or reorder UDP packets](../udp_relay.md) between them,
add `@gentest//:gentest_udp_relay`.
For a [native watchdog](../notifications.md#launch-a-watched-process),
use `@gentest//:gentest_notifications_native`. It brings in the portable
notification model. These libraries require neither a test runner nor code
generation.

## Rules

| Rule | Creates |
| --- | --- |
| `gentest_attach_codegen` | A `cc_test` from annotated headers and an optional `.cpp` file. |
| `gentest_add_mocks` | A `cc_library` with gentest mocks generated from one mock definitions header. |
| `gentest_attach_codegen_modules` | A `cc_test` from a named-module interface unit. |
| `gentest_add_mocks_modules` | A `cc_library` with a generated mock module. |
| `gentest_codegen_toolchain` | The toolchain that supplies `gentest_codegen` and the host Clang. See [Exec toolchain contract](#exec-toolchain-contract). |
| `gentest_death_test` | A separate test for one [death case](#death-tests). |

The [Bazel example](../../examples/bazel) is a complete workspace with two suites
and a mock. For modules, see the
[Bzlmod consumer test](../../tests/downstream/bazel_bzlmod_consumer).

## Test targets

`gentest_attach_codegen` needs `src`, `source_hdrs`, or both:

- **Header-only.** List the annotated headers in `source_hdrs` and leave out
  `src`. Codegen scans each header on its own.
- **Out-of-line definitions.** Also pass one `src` file, which must include the
  annotated headers listed in `source_hdrs`. It is the only file codegen scans
  (see [Writing tests](../writing_tests.md)).

| Attribute | Meaning |
| --- | --- |
| `name` | The `cc_test` name. |
| `source_hdrs` | Annotated headers and other headers that the test reads, as file paths in the same package. |
| `src` | One `.cpp` file with out-of-line definitions. |
| `main` | A source file with your own `main()`. Without it, the test links `@gentest//:gentest_main`. The test always links `@gentest//:gentest_runtime`. |
| `mock_targets` | Mock targets from `gentest_add_mocks` in the same package. |
| `deps` | Libraries the test uses. Their headers, include roots and definitions (`CcInfo`) reach codegen too. |
| `defines` | Definitions for codegen and the compiler. |
| `clang_args` | Flags for codegen and the compiler. |
| `source_includes` | Include directories relative to the target package, shared by codegen and the compiler. Declare the headers in `source_hdrs` or `deps`. |
| `linkopts`, `visibility` | Passed to the `cc_test`. |

Pass flags that change which tests are declared to `gentest_attach_codegen`.
For example, use `defines = ["ENABLE_SLOW=1"]` for tests inside
`#if ENABLE_SLOW`. Bazel's `--copt` and `--cxxopt` alone leave those tests
out of discovery. Check the result with `--list-tests`.

Declare every header the generator reads. Put headers in this package
in `source_hdrs`. Use `deps` for libraries in other packages and
`mock_targets` for [generated mocks](#mocks). For example, a suite with
out-of-line definitions can depend on a library in another package.

```starlark
gentest_attach_codegen(
    name = "service_tests",
    src = "tests/service_tests.cpp",
    source_hdrs = ["tests/service_tests.hpp"],
    deps = ["//app:service"],
)
```

### Death tests

Declare one Bazel target per [death test](../death_tests.md). The suite can
use either header or module registration.

```starlark
load("@gentest//bazel:defs.bzl", "gentest_death_test")

gentest_death_test(
    name = "fatal_input",
    suite = ":service_tests",
    case = "crash/fatal_input",
    expect = "invalid input",
)
```

`bazel test //:fatal_input` launches `gentest_supervise` with the suite from
the target's runfiles. The test uses Bazel's Bash toolchain, including on
Windows. Set `timeout_ms` for a total deadline,
`inactivity_ms` for a progress deadline, or `extra_args` for the test executable.
Bazel counts a runtime skip as a successful test. Its test log records
`[ SKIP ]` with the case name.

## Mocks

`gentest_add_mocks` creates a library of gentest mocks from a mock
definitions header. A test uses it by listing it in `mock_targets`. The rules
generate gentest mocks only; the gMock and Trompeloeil backends need CMake. See
[Mocks](../mock_generation.md) for writing mock definitions and expectations.

```starlark
load("@gentest//bazel:defs.bzl", "gentest_add_mocks", "gentest_attach_codegen")

gentest_add_mocks(
    name = "app_mocks",
    defs = ["tests/mock_defs.hpp"],
    support_hdrs = ["tests/service.hpp"],
    public_header = "app_mocks.hpp",
)

gentest_attach_codegen(
    name = "my_tests",
    source_hdrs = ["tests/cases.hpp"],
    mock_targets = [":app_mocks"],
)
```

Write the mock definitions header and the test as in
[Mocks](../mock_generation.md). The test includes the generated header by its
`public_header` name, for example `#include "app_mocks.hpp"`.

| Attribute | Meaning |
| --- | --- |
| `name` | The `cc_library` name; list it in `mock_targets`. |
| `defs` | Exactly one mock definitions header, as a file path in the same package. |
| `support_hdrs` | Headers in the same package that the mock definitions include, by relative path or by path from the repository root. Use `[]` if there are none. |
| `public_header` | Include path of the generated header, such as `api/app_mocks.hpp`. |
| `deps` | Libraries whose headers the mock definitions header includes. Their `CcInfo` also reaches the codegen of tests that use the mocks. |
| `defines`, `clang_args` | Used for the mock codegen and the mock library only; tests that use the mocks don't get them. |
| `linkopts`, `visibility` | Passed to the `cc_library`. |

If you omit `support_hdrs`, Bazel includes `.h`, `.hh`, `.hpp`, `.hxx` and
`.inc` files under the mock definitions subdirectory. At the package root
it adds no headers automatically. List the headers explicitly to avoid
regenerating mocks when an unrelated header changes.

## Named modules

Module rules need:

- `--experimental_cpp_modules`, for example in your `.bazelrc`;
- Clang as the C++ compiler of your tests. The rules turn on Bazel's
  `cpp_modules` feature and compile with the Clang flag
  `-fmodules-embed-all-files`. Bazel's auto-configured C++ toolchain uses the
  compiler named by `CC`, so point `CC` and `CXX` at Clang and forward them
  with `--repo_env`;
- `clang_scan_deps` in the exec toolchain. The local fallback finds
  `clang-scan-deps` next to `GENTEST_BAZEL_LOCAL_CLANG` or on `PATH`.

`.bazelrc`:

```text
build --experimental_cpp_modules
```

`BUILD.bazel`:

```starlark
load("@gentest//bazel:defs.bzl", "gentest_add_mocks_modules", "gentest_attach_codegen_modules")

gentest_add_mocks_modules(
    name = "app_module_mocks",
    defs = [
        "tests/service.cppm",
        "tests/mock_defs.cppm",
    ],
    defs_modules = [
        "app.service",
        "app.mock_defs",
    ],
    module_name = "app.mocks",
)

gentest_attach_codegen_modules(
    name = "my_module_tests",
    src = "tests/cases.cppm",
    main = "tests/main.cpp",
    mock_targets = [":app_module_mocks"],
    deps = ["@gentest//:gentest"],
)
```

Export the cases and fixtures in `app.cases`. In `tests/mock_defs.cppm`,
export `app.mock_defs`, re-export `gentest.mock` and `app.service`, and
declare the mock alias. Import `gentest` and `app.mocks` from `app.cases`.
See [Named modules](../modules.md) and the complete source files in
[`tests/downstream/bazel_bzlmod_consumer/tests`](../../tests/downstream/bazel_bzlmod_consumer/tests).

Run the suite and list its cases.

```bash
export CC=/usr/lib/llvm-23/bin/clang
export CXX=/usr/lib/llvm-23/bin/clang++
export GENTEST_BAZEL_LOCAL_CLANG=/usr/lib/llvm-23/bin/clang++
bazel test \
  --repo_env=CC \
  --repo_env=CXX \
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG \
  //:my_module_tests
bazel run \
  --repo_env=CC \
  --repo_env=CXX \
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG \
  //:my_module_tests \
  -- \
  --list
```

`gentest_attach_codegen_modules` takes the attributes of
`gentest_attach_codegen`, except:

- `src` is required: the module interface unit. The test compiles it
  unchanged as its `module_interfaces`.
- `main` is required.
- List the libraries for your imports in `deps`.
- `mock_targets` come from `gentest_add_mocks_modules`.

| Import | Bazel dependency |
| --- | --- |
| `gentest` | `@gentest//:gentest` |
| `gentest.assertions` | `@gentest//:gentest_assertions` |
| `gentest.bench_util` | `@gentest//:gentest_bench_util` |
| `gentest.mock` | `@gentest//:gentest_mock` |

`gentest_add_mocks_modules` takes these attributes. The library it creates
depends on `@gentest//:gentest` and `@gentest//:gentest_mock`.

| Attribute | Meaning |
| --- | --- |
| `name` | The `cc_library` name; list it in `mock_targets`. |
| `defs` | One or more module interface units. |
| `defs_modules` | The module name of each `defs` file, in the same order. |
| `module_name` | The name of the generated module that tests import. |
| `deps`, `defines`, `clang_args`, `linkopts`, `visibility` | As for `gentest_add_mocks`. |

Codegen knows the module names of gentest's own modules and of the mock targets
in `mock_targets`. It doesn't map modules from other `deps`.

## Exec toolchain contract

Codegen actions take `gentest_codegen` and the host Clang only from an
exec-platform `gentest_codegen_toolchain`. They never take a compiler from the
target C++ toolchain, from `PATH` or from the action environment. That keeps a
host-built code generator out of target dependencies when you cross-compile;
[Host toolchains and cross-compiling](host_toolchain_sysroots.md) covers the
target side.

Define the toolchain in a tool package and register it from your root
`MODULE.bazel`. The labels below stand for repositories that you provide:

```starlark
# tools/gentest_codegen/BUILD.bazel
load("@gentest//bazel:defs.bzl", "gentest_codegen_toolchain")

gentest_codegen_toolchain(
    name = "impl",
    exec_os = "linux",
    codegen = "@my_gentest_tools//:gentest_codegen",
    clang = "@my_llvm//:clangxx",
    # Required by gentest_add_mocks_modules and gentest_attach_codegen_modules.
    clang_scan_deps = "@my_llvm//:clang_scan_deps",
    # Files that the executables' own files and runfiles don't already provide.
    runtime_files = [
        "@my_llvm//:clang_runtime_files",
        "@my_llvm//:cxx_standard_library_files",
    ],
    # Ordered marker files, each directly inside a C++ standard library include root.
    cxx_standard_library_roots = [
        "@my_llvm//:libcxx/include/c++/v1/gentest_root.marker",
    ],
    # Linux and Windows: ordered marker files for Clang's resource headers and
    # every C system include root.
    system_include_roots = [
        "@my_llvm//:lib/clang/23/include/gentest_root.marker",
        "@my_llvm//:sysroot/usr/include/gentest_root.marker",
    ],
)

toolchain(
    name = "registered",
    toolchain = ":impl",
    toolchain_type = "@gentest//bazel:gentest_codegen_toolchain_type",
    exec_compatible_with = ["@platforms//os:linux"],
)
```

```starlark
# MODULE.bazel
bazel_dep(name = "platforms", version = "1.0.0")
register_toolchains("//tools/gentest_codegen:registered")
```

| Attribute | Required | Meaning |
| --- | --- | --- |
| `codegen` | yes | Executable label of `gentest_codegen` for the exec platform. |
| `clang` | yes | Executable label of the host Clang. |
| `clang_scan_deps` | for module rules | Executable label of `clang-scan-deps`. |
| `exec_os` | yes | `linux`, `macos` or `windows`: how gentest invokes the tools. |
| `runtime_files` | no | Every other file the tools need: Clang's resource directory, shared libraries (DLLs on Windows), the `clang-scan-deps` closure, the complete C++ standard library header trees and, on macOS, the SDK. |
| `cxx_standard_library_roots` | yes | Ordered marker files, each directly inside a C++ standard library include root. |
| `system_include_roots` | Linux and Windows | Ordered marker files for Clang's resource include directory and every C or SDK system include root. On Windows these are the Clang resource, MSVC, UCRT and Windows SDK include roots. |
| `macos_sdk_root` | macOS | A marker file directly under the SDK root, or the SDK tree itself. |

The attributes `local_only`, `local_clang_path` and `local_macos_sdk_root` are
for gentest's local fallback; don't set them in a packaged toolchain. Analysis
stops with a message that names the attribute when a required one is missing.

Match `exec_compatible_with` to `exec_os` using `@platforms//os:linux`,
`@platforms//os:osx` or `@platforms//os:windows`. Bazel uses these
constraints to select the toolchain.

Package a relocatable LLVM distribution including its resource headers and
runtime files. Include LLVM and Clang DLLs on Windows. The actions have no
host `PATH`. On macOS, package the SDK and its settings file as well.
Clang 23 and newer read SDK settings that Bazel's local macOS C++ toolchain
may omit.

## Local fallback

gentest's `MODULE.bazel` registers a fallback exec toolchain from the
repository `@gentest_local_exec_tools`. The repository rule reads these
variables; pass each one with `--repo_env`:

| Variable | Meaning |
| --- | --- |
| `GENTEST_BAZEL_LOCAL_CLANG` | Full path of the host `clang++`. Without it, the fallback is not available. |
| `GENTEST_BAZEL_LOCAL_CLANG_SCAN_DEPS` | The `clang-scan-deps` to use. Default: `clang-scan-deps-<N>` (for a Clang named `clang++-<N>` or `clang-<N>`) or `clang-scan-deps` next to the Clang, then the same names on `PATH`. |
| `GENTEST_BAZEL_LOCAL_SDKROOT` | macOS only, and required there: the SDK path, for example from `xcrun --show-sdk-path`. It must contain `SDKSettings.json` or `SDKSettings.plist`. |

The fallback runs unsandboxed on Linux and macOS and disables remote
execution and all action caches for code generation. Leave
`GENTEST_BAZEL_LOCAL_CLANG` unset when using a packaged toolchain.
