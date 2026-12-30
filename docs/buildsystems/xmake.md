# Xmake

Load the Lua helper from a [gentest installation](../install/linux.md).
The helper uses [header registration](../writing_tests.md) by default.
Set `kind = "modules"` for [named modules](#named-modules).

## Quick start

Use a C++20 compiler and a host Clang. Set `gentest_prefix` to a native
install that includes `bin/gentest_codegen`. If the prefix doesn't include
fmt, add `add_requires("fmt")` near the top of the file.

The helper links the runtime. Supply your own `main()` as shown below.

`xmake.lua`:

```lua
set_project("my_tests")
set_languages("cxx20")
add_rules("mode.debug", "mode.release")

local gentest_prefix = "/opt/gentest"
local generator = is_host("windows") and "gentest_codegen.exe" or "gentest_codegen"

includes(path.join(gentest_prefix, "share", "gentest", "xmake", "gentest.lua"))

gentest_configure({
    project_root = os.projectdir(),
    gentest_root = gentest_prefix,
    incdirs = {"tests"},
    gentest_common_defines = {},
    gentest_common_cxxflags = {"-Wno-attributes"},
    codegen = {
        exe = path.join(gentest_prefix, "bin", generator),
    },
})

target("my_tests")
    set_kind("binary")
    gentest_attach_codegen({
        name = "my_tests",
        headerfiles = {"tests/cases.hpp"},
        main = "tests/main.cpp",
        output_dir = "build/gentest/my_tests",
    })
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

In `tests/main.cpp`, pass command-line options to the runner.

```cpp
#include "gentest/runner.h"

auto main(int argc, char **argv) -> int { return gentest::run_all_tests(argc, argv); }
```

Run the whole suite, then pass a [runner option](../command_line.md) after
the target name to select just one case.

```bash
xmake f \
  -m debug
xmake build my_tests
xmake run my_tests
xmake run my_tests --run=demo/addition
```

On Linux, when the Gentest prefix supplies shared fmt, the helper adds its
library directory to the test executable's runtime search path. A target built
under the prefix uses an executable-relative path and can move with the SDK.
A target built elsewhere uses the configured prefix's library directory.

The [Xmake example](../../examples/xmake) is a complete project with two suites and
a mock.

## Configuration

`gentest_configure({...})` sets the options that every later helper call uses.
Call it once, after `includes(...)` and before your targets; a second call
replaces every setting.

| Key | Required | Meaning |
| --- | --- | --- |
| `project_root` | yes | Usually `os.projectdir()`. Relative paths in helper calls are resolved against it. |
| `incdirs` | yes | Include directories for every helper target and for codegen. |
| `gentest_common_defines` | yes | Definitions for every helper target and for codegen; `-D` is added when missing. May be empty. |
| `gentest_common_cxxflags` | yes | C++ flags for every helper target and for codegen. |
| `gentest_root` | no | A gentest install prefix or source checkout: a directory with `include/gentest/runner.h` or `include/gentest/gentest.cppm`. Without it, the helper guesses from `helper_root`, then the project root. |
| `helper_root` | no | The directory that holds `gentest.lua`; used only to guess `gentest_root`. |
| `codegen` | no | `{ exe = ..., clang = ..., scan_deps = ... }`: see [Choosing the tools](#choosing-the-tools). |
| `gentest_module_files` | for modules | gentest's module interface files, absolute or relative to `gentest_root`. See [Named modules](#named-modules). |
| `codegen_project_root` | no | A gentest source checkout to build `gentest_codegen` from; see [Building gentest_codegen from a checkout](#building-gentest_codegen-from-a-checkout). |

## Choosing the tools

The helper resolves three tools when a target builds:

| Tool | Order |
| --- | --- |
| `gentest_codegen` | `codegen.exe`, then the `GENTEST_CODEGEN` environment variable, then a copy that the helper builds from a gentest checkout. |
| Host Clang | `codegen.clang`, then `GENTEST_CODEGEN_HOST_CLANG`, then the target's C++ compiler when it is Clang. Otherwise `gentest_codegen` looks for one itself; [Host toolchains and cross-compiling](host_toolchain_sysroots.md) lists that order. |
| `clang-scan-deps` (modules only) | `codegen.scan_deps`, then `GENTEST_CODEGEN_CLANG_SCAN_DEPS`, then the directory of the host Clang: `clang-scan-deps-<N>` next to `clang++-<N>`, then `clang-scan-deps`. |

A relative path is looked up under `project_root`; a bare name such as
`clang++` is looked up on `PATH`. A `codegen` entry, `GENTEST_CODEGEN_HOST_CLANG`
or `GENTEST_CODEGEN_CLANG_SCAN_DEPS` that doesn't resolve to a file stops the
build; a `GENTEST_CODEGEN` that doesn't resolve is skipped. Prefer the `codegen`
table when you own the `xmake.lua`, and the environment variables for
overrides from the shell. On Windows the code generator is
`gentest_codegen.exe`. To build for another target, see
[Host toolchains and cross-compiling](host_toolchain_sysroots.md).

## Standalone libraries in the source checkout

When defining a target in the repository's `xmake.lua` on Linux, macOS or
Windows, use `add_deps("gentest_process")` for [child process ownership](../process.md),
`add_deps("gentest_udp_relay")` for [UDP loss, delay and reordering](../udp_relay.md)
or `add_deps("gentest_notifications_native")` for the
[native watchdog](../notifications.md#launch-a-watched-process).
These targets work independently of the test runner. The installed Lua
helper does not define the checkout's targets.

## Test targets

`gentest_attach_codegen({...})` turns the current target into a gentest test
executable. Call it inside a `target(...)` block with `set_kind("binary")`.

For header registration, give `source`, `headerfiles`, or both.

- **Header-only.** List the annotated headers in `headerfiles` and leave out
  `source`. Codegen scans each header on its own.
- **Out-of-line definitions.** Also pass one `source` file, which must include
  the annotated headers. It is the only file codegen scans (see
  [Writing tests](../writing_tests.md)).

For definitions in `tests/cases.cpp`, include `cases.hpp` in that file and
replace the quick start's target with this one.

```lua
target("my_tests")
    set_kind("binary")
    gentest_attach_codegen({
        name = "my_tests",
        source = "tests/cases.cpp",
        headerfiles = {"tests/cases.hpp"},
        main = "tests/main.cpp",
        output_dir = "build/gentest/my_tests",
    })
```

| Option | Meaning |
| --- | --- |
| `name` | Required. The target name. |
| `kind` | `"headers"` (default) or `"modules"`. |
| `output_dir` | Required. Directory for the generated files, relative to `project_root` or absolute. Use one directory per target. |
| `headerfiles` | Annotated headers. |
| `incremental` | Header-only suites with several headers reuse discovery results by default. Set to `false` to rescan all headers. |
| `source` | Header registration: one `.cpp` file with out-of-line definitions. Modules: the module interface unit, required. |
| `main` | An extra source file, normally your `main()`. |
| `includes` | Include directories for the target and for codegen. |
| `deps` | Targets to depend on: mock targets, a public-modules target, or `{ target = ..., include_dirs = {...} }` tables (also `include_dir`) whose directories reach codegen. |
| `defines` | Definitions for the target and for codegen. |
| `clang_args` | Flags for codegen; the helper also adds them to the target's C++ flags. |
| `module_name` | Modules: the name of the module that `source` exports. Required. |
| `public_modules_via_deps` | Modules: take gentest's modules from a `gentest_add_public_modules` target in `deps`. |

Pass flags that change which tests are declared to `gentest_attach_codegen`.
For example, use `clang_args = {"-std=c++23"}` for tests guarded by
`__cplusplus`. With `set_languages("cxx23")` alone, discovery still uses
C++20. Use `defines` for conditional tests and check the result with
`--list-tests`.

Codegen also sees `incdirs`, `gentest_common_defines`,
`gentest_common_cxxflags`, the include directories of the Xmake packages the
target uses, and the include directories of helper-created targets in `deps`.
It doesn't see the include directories or modules of your other Xmake targets;
pass those through `includes`, a `deps` table or `clang_args`.

Xmake tracks headers read during test discovery. If you add an optional
header guarded by `__has_include`, rebuild the target to discover its tests.

```bash
xmake build -r my_tests
```

### Death tests

To register a [death test](../death_tests.md), call `gentest_add_death_test`
after declaring the suite target. Use the full Gentest case name.

```lua
gentest_add_death_test({
    name = "fatal_input",
    suite = "my_tests",
    case = "crash/fatal_input",
    expect = "invalid input",
})
```

Run it with `xmake test fatal_input/death`. The helper uses the installed
`bin/gentest_supervise` or builds the supervisor alongside an in-tree suite.
It accepts optional `timeout_ms`, `inactivity_ms` and extra test executable
`args`. Xmake counts a runtime skip as a successful test and the supervisor
prints `[ SKIP ]` with the case name.

## Mocks

`gentest_add_mocks({...})` turns the current target into a mock target that
generates gentest mocks from mock definitions headers. A test target uses it
through `deps`. The helper generates gentest mocks only; the gMock and
Trompeloeil backends need CMake. See [Mocks](../mock_generation.md) for writing
mock definitions and expectations.

```lua
target("app_mocks")
    set_kind("static")
    gentest_add_mocks({
        name = "app_mocks",
        defs = {"tests/mock_defs.hpp"},
        header_name = "app_mocks.hpp",
        output_dir = "build/gentest/app_mocks",
    })

target("my_tests")
    set_kind("binary")
    gentest_attach_codegen({
        name = "my_tests",
        headerfiles = {"tests/cases.hpp"},
        main = "tests/main.cpp",
        output_dir = "build/gentest/my_tests",
        deps = {"app_mocks"},
    })
```

Include the generated header with `#include "app_mocks.hpp"`. For
out-of-line definitions, add `source = "tests/cases.cpp",` to the
`gentest_attach_codegen` call above and keep `deps = {"app_mocks"}`.

| Option | Meaning |
| --- | --- |
| `name` | Required. The target name. |
| `kind` | `"headers"` (default) or `"modules"`. |
| `defs` | Required. Mock definitions headers, or module interface units for modules. One or more. |
| `output_dir` | Required. Directory for the generated files. |
| `header_name` | Header registration: required. File name of the generated header that tests include. |
| `target_id` | Prefix of the generated file names. Default: `name` with every character other than a letter, digit or `_` replaced by `_`. |
| `headerfiles` | Headers to attach to the target. Default: `defs`. |
| `deps` | As for test targets. |
| `defines`, `clang_args` | As for test targets. |
| `defs_modules` | Modules: the module name of each `defs` file, in the same order. Required. |
| `module_name` | Modules: the name of the generated module that tests import. Required. |
| `public_modules_via_deps` | Modules: as for test targets. |

A header-registration mock target can take several mock definitions headers.

## Named modules

Install gentest with `-DGENTEST_ENABLE_PUBLIC_MODULES=ON`. Use Clang for
the target and [locate `clang-scan-deps`](#choosing-the-tools).
Check the [module requirements](../modules.md#requirements).

Keep the quick start through `includes(...)`. Replace the configuration and
target with the following. Build gentest's module interfaces once with
`gentest_add_public_modules`, then share them across targets using
`public_modules_via_deps = true`.

```lua
gentest_configure({
    project_root = os.projectdir(),
    gentest_root = gentest_prefix,
    incdirs = {"tests"},
    gentest_common_defines = {},
    gentest_common_cxxflags = {"-Wno-attributes"},
    gentest_module_files = {
        "include/gentest/gentest.cppm",
        "include/gentest/gentest.mock.cppm",
        "include/gentest/gentest.assertions.cppm",
        "include/gentest/gentest.bench_util.cppm",
    },
    codegen = {
        exe = path.join(gentest_prefix, "bin", generator),
    },
})

target("gentest_modules")
    set_kind("moduleonly")
    gentest_add_public_modules({
        output_dir = "build/gentest/modules",
    })

target("app_module_mocks")
    set_kind("static")
    add_deps("gentest_modules")
    gentest_add_mocks({
        name = "app_module_mocks",
        kind = "modules",
        defs = {"tests/service.cppm", "tests/mock_defs.cppm"},
        defs_modules = {"app.service", "app.mock_defs"},
        module_name = "app.mocks",
        output_dir = "build/gentest/app_module_mocks",
        public_modules_via_deps = true,
    })

target("my_module_tests")
    set_kind("binary")
    gentest_attach_codegen({
        name = "my_module_tests",
        kind = "modules",
        module_name = "app.cases",
        source = "tests/cases.cppm",
        main = "tests/main.cpp",
        output_dir = "build/gentest/my_module_tests",
        deps = {"gentest_modules", "app_module_mocks"},
        public_modules_via_deps = true,
    })
```

Export the cases and fixtures in `app.cases`. In `tests/mock_defs.cppm`,
export `app.mock_defs`, re-export `gentest.mock` and `app.service`, and
declare the mock alias. Import `gentest` and `app.mocks` from `app.cases`.
See [Named modules](../modules.md) and the complete source files in
[`tests/downstream/xmake_xrepo_consumer/tests`](../../tests/downstream/xmake_xrepo_consumer/tests).

`gentest_add_public_modules({...})` takes `output_dir` (required), `defines`
and `clang_args`, and compiles gentest's module files as public module units of
its target.

Configure with Clang as the target compiler:

```bash
xmake f \
  -m debug \
  --cc=/usr/lib/llvm-23/bin/clang \
  --cxx=/usr/lib/llvm-23/bin/clang++
xmake build my_module_tests
xmake run my_module_tests --list
```

### macOS

Pass `--toolchain=llvm`, and point `--sdk` at the LLVM prefix so that Xmake
doesn't fall back to Apple's compiler:

```bash
xmake f \
  -m debug \
  --toolchain=llvm \
  --sdk=/opt/homebrew/opt/llvm@23 \
  --cc=/opt/homebrew/opt/llvm@23/bin/clang \
  --cxx=/opt/homebrew/opt/llvm@23/bin/clang++
```

### Windows

Use Xmake's LLVM toolchain. When you configure with `--toolchain=llvm` or a
Clang `--cxx` on Windows, each helper call also sets, on its target:

- the `llvm` toolchain;
- the static runtime: `MT`, or `MTd` in debug mode;
- the definitions `FMT_USE_CONSTEVAL=0`, `_ITERATOR_DEBUG_LEVEL=0` and
  `_HAS_ITERATOR_DEBUGGING=0`.

`GENTEST_XMAKE_WINDOWS_RUNTIME` overrides the runtime and
`GENTEST_XMAKE_WINDOWS_DEFINES` the definitions (separated by `;`). Setting
either one replaces both defaults, so set both. A gentest install built with
CMake and Clang on Windows uses the static release runtime `MT` in every
configuration. A debug-mode Xmake build against it needs `MT` too:

```powershell
$env:GENTEST_CODEGEN_HOST_CLANG = "C:/llvm/bin/clang++.exe"
$env:GENTEST_CODEGEN_CLANG_SCAN_DEPS = "C:/llvm/bin/clang-scan-deps.exe"
$env:GENTEST_XMAKE_WINDOWS_RUNTIME = "MT"
$env:GENTEST_XMAKE_WINDOWS_DEFINES = "FMT_USE_CONSTEVAL=0;_ITERATOR_DEBUG_LEVEL=0;_HAS_ITERATOR_DEBUGGING=0"
xmake f `
  -c `
  -y `
  -m debug `
  --toolchain=llvm `
  --cc=C:/llvm/bin/clang.exe `
  --cxx=C:/llvm/bin/clang++.exe
xmake build my_module_tests
```

Call `gentest_apply_windows_llvm_toolchain()` in other targets that should use
the same settings. It does nothing on other hosts.

## Building gentest_codegen from a checkout

Set `codegen_project_root` in `gentest_configure` to your gentest checkout.
Omit `codegen.exe` and unset `GENTEST_CODEGEN`. The helper uses CMake to
build a Release generator for the host.

## Using xrepo

To wrap a local installation as an xrepo package, use the
[package definition](../../tests/downstream/xmake_xrepo_consumer/repo/packages/g/gentest/xmake.lua)
and [consumer project](../../tests/downstream/xmake_xrepo_consumer) as a starting
point. The gentest install omits the xrepo package definition.
