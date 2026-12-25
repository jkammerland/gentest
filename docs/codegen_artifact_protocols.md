# Codegen artifact protocols

This page is a reference for connecting `gentest_codegen` to a build system:
the command lines codegen accepts, the files it writes, and the JSON manifests
that describe them. gentest's CMake, Meson, Xmake, and Bazel support follow
these protocols; to use one of those, see
[Choosing a build system](buildsystems/downstream_consumers.md) instead.

## Rules for a build integration

- Decide every output path before codegen runs, and pass each one on the
  command line. Codegen writes a valid source even when an output has nothing
  to register.
- Give codegen the compile commands of its inputs: a compilation database
  (`--compdb <dir>`, the directory that holds `compile_commands.json`) or
  compiler arguments after `--`. With a database, the arguments after `--` are
  added to each command.
- Windows limits the length of a command. To pass more arguments, write the
  options and input files to a response file and pass `@<file>`. Keep `--` and
  the compiler arguments on the command line.
- Don't parse C++ sources to classify modules, find mocks, or decide what to
  register. Codegen does that.
- Treat the manifests codegen writes as outputs to check, not as input for
  planning the build.
- Pass `--depfile <file>`. The depfile names codegen's outputs as targets and
  every file codegen read as a dependency.

## Manifests

| Manifest | `schema` value | Schema | Written by |
| --- | --- | --- | --- |
| Artifact manifest | `gentest.artifact_manifest.v1` | [gentest.artifact_manifest.v1.schema.json](schemas/gentest.artifact_manifest.v1.schema.json) | `--artifact-manifest <file>`, for header and module registration |
| Mock manifest | `gentest.mock_manifest.v1` | [gentest.mock_manifest.v1.schema.json](schemas/gentest.mock_manifest.v1.schema.json) | `gentest_codegen inspect-mocks --mock-manifest-output <file>` |

The `schema` value is part of the protocol. Codegen rejects a manifest that
carries any other value.

With `--prune-registrations`, codegen also deletes registration files that it
wrote earlier and no longer needs. It finds them through `registration_hashes`
in the previous artifact manifest, which maps each registration file beside the
manifest to a hash. The CMake integration passes this option.

## Header registration

For tests declared in headers, generate one registration source per input
file. Compile the generated sources alongside your own.

Here, `tests/cases.cpp` includes `tests/cases.hpp`. Passing the header as
a second input lets the generator find its tests even if the source stops
including it.

```bash
gentest_codegen \
  --source-root . \
  --output-dir gen \
  --header-registration-output gen/tu_0000_cases.header_registration.gentest.cpp \
  --input-kind source \
  --compile-context-id my_tests:tests/cases.cpp \
  --header-registration-output gen/tu_0001_cases.header_registration.gentest.cpp \
  --input-kind header \
  --compile-context-id my_tests:tests/cases.hpp \
  --artifact-manifest gen/my_tests.artifact_manifest.json \
  --depfile gen/my_tests.gentest.d \
  tests/cases.cpp tests/cases.hpp \
  -- -std=c++20 -I. -I/path/to/gentest/include
```

Compile `tests/cases.cpp` as usual and add both generated sources to the same
target, compiled with the same flags.

| Option | Meaning |
| --- | --- |
| `--output-dir <dir>` | Directory for generated files. Required. |
| `--header-registration-output <file>` | The registration source for one input. Repeat it once per input, in input order. |
| `--input-kind <kind>` | Use `source` for a source file and `header` for a header. Repeat once per input, in order. |
| `--compile-context-id <id>` | The compile context of one input, recorded in the manifest. The bundled integrations pass `<target>:<source>`. Repeat it once per input. |
| `--artifact-manifest <file>` | Where to write the artifact manifest. |
| `--depfile <file>` | Where to write the depfile. |
| `--source-root <dir>` | Root for the relative source paths gentest records for each case. |
| `--compdb <dir>` | Directory that holds `compile_commands.json`. Without it, codegen builds each file's command from the host Clang and the arguments after `--`; see [Host toolchains and cross-compiling](buildsystems/host_toolchain_sysroots.md). |

### What codegen writes

- A non-empty registration source includes only the annotated headers and
  gentest's registration support. It never includes a `.cpp`; the linker joins
  the registrations with the definitions.
- The generator scans source files first. It scans a listed header separately
  only if no source included it. In this example the second registration
  source contains just a comment, so the tests are registered once.
- Codegen spells each header include as follows. When the source part of
  `--compile-context-id` is a relative path and the header's path contains
  that source's directory, the include starts at that directory. If that would
  name another file, as for `sub/tests/a.hpp` beside `tests/cases.cpp`, the
  include starts further up, at `sub/`. Otherwise,
  when `--source-root` is relative, the include is relative to it. Otherwise it
  is relative to the generated source, or absolute when a symlink between the
  two makes a relative path ambiguous. CMake passes absolute ids and an
  absolute source root, so its includes are relative to the generated source.
  In the example the generated source includes `"tests/cases.hpp"`, so the
  arguments contain `-I.`.

The manifest has one entry in `sources` and one in `artifacts` per input file.

- Each source records its path in `scan_source` and its kind in
  `scan_slot_kind` (`authored-tu` for `source`, `fallback-header` for `header`).
  Its `kind` is `"cxx-header-declaration-registration"`.
  The `compile_context_fingerprint` is a `sha256:` hash of the normalized
  compiler flags.
- Each artifact has `compile_as: "cxx-header-declaration-registration"`,
  `target_attachment: "append-generated-source"`,
  `includes_authored_source: false`, `replaces_authored_source: false`, and the
  same fingerprint as its source.

### Compile commands and fingerprints

If you supply a compilation database, include exactly one command per
registration source. The generator uses that command's compiler flags to
scan the corresponding input. It can use the input's own command when the
fingerprints match. If the scan changes the meaning or order of those flags,
the generator reports the affected input.

## Module registration

Module registration covers cases declared in a named module. For each primary
module interface unit, codegen writes a header and an ordinary C++ source that
imports the module and registers its exported cases. CMake selects it with
`gentest_attach_codegen(<target> MODULE_REGISTRATION FILE_SET <name>)`; the
rules for module tests are in [Named modules](modules.md).

```bash
gentest_codegen \
  --compdb build \
  --clang-scan-deps clang-scan-deps \
  --output-dir gen \
  --tu-header-output gen/tu_0000_cases.gentest.h \
  --discover-mocks \
  --mock-manifest-output gen/my_tests.mock_manifest.json \
  --module-registration-output gen/tu_0000_cases.registration.gentest.cpp \
  --compile-context-id my_tests:tests/cases.cppm \
  --artifact-manifest gen/my_tests.artifact_manifest.json \
  --depfile gen/my_tests.gentest.d \
  tests/cases.cppm \
  -- -std=c++20 -I/path/to/gentest/include
```

- Named-module inputs need `--clang-scan-deps <path>` (or the
  `GENTEST_CODEGEN_CLANG_SCAN_DEPS` environment variable) and an entry in the
  compilation database. Without them codegen stops with
  `named-module codegen requires clang-scan-deps` or
  `no compilation database entry available for '<file>'`.
- Codegen finds the installed [public module interfaces](modules.md#use-the-gentest-modules)
  in `include/gentest/` through the include path.
- Pass one `--tu-header-output` and one `--module-registration-output` per
  input, in input order.

The generated source imports the module and includes the generated header. It
never includes the `.cppm` and never declares a module. Compile it as part of
the test target.

Its artifact entry has `compile_as: "cxx-module-importer-registration"`,
`imports: ["<module>"]`, `target_attachment: "private-generated-source"`, and
`requires_module_scan: true`, and lists the generated header and its directory
in `generated_headers` and `generated_include_dirs`. The source entry has
`kind: "module-primary-interface"`, the module name, and `partition: null`.

Export the cases and their fixture types so the generated code can use them
after importing the module. CMake checks for direct mock uses during
registration. Generate mocks in a separate target as described in
[Named modules](modules.md).

## Mocks

A mock target generates the code behind `gentest::mock<T>` from a mock
definitions header (`DEFS`), or from a mock definitions module for named
modules. The bundled integrations generate mocks in one codegen run. Codegen can
also split the work into two runs around a mock manifest.

### One run

Pass `--discover-mocks`, the mock output paths, and the definitions. For a mock
definitions header, `--mock-public-header` names the header that tests include:

```bash
gentest_codegen \
  --source-root . \
  --discover-mocks \
  --output-dir gen \
  --tu-header-output gen/tu_0000_service_mocks.gentest.h \
  --mock-registry gen/service_mock_registry.hpp \
  --mock-impl gen/service_mock_impl.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0000_header.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0000_header.hpp \
  --mock-public-header gen/service_mocks.hpp \
  --depfile gen/service_mocks.d \
  tests/service_mocks.hpp \
  -- -std=c++20 -I. -I/path/to/gentest/include
```

Codegen also writes one header per input. Name it with `--tu-header-output`;
otherwise it is `<output-dir>/<input stem>.h`.

### Two runs around a mock manifest

`inspect-mocks` finds the mocks and writes a mock manifest. `emit-mocks` reads
the manifest and writes the mock headers, but not `--mock-public-header`. The
two runs are separate build steps:

```bash
gentest_codegen inspect-mocks \
  --mock-manifest-output gen/service.mock_manifest.json \
  tests/service_mocks.hpp \
  -- -std=c++20 -I. -I/path/to/gentest/include

gentest_codegen emit-mocks \
  --mock-manifest-input gen/service.mock_manifest.json \
  --mock-registry gen/service_mock_registry.hpp \
  --mock-impl gen/service_mock_impl.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0000_header.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0000_header.hpp \
  --depfile gen/service_mocks.d
```

`emit-mocks` rejects a manifest with another `schema` value, a field of the
wrong type or an unknown field, and a named-module mock from a module missing
from the manifest.

### Mock headers

Supply a registry header and an implementation header for types outside named
modules, even when all your types belong to modules. Then supply one more
pair for each named module in input order. The manifest lists those modules
in `mock_output_domain_modules`.

A build that knows its module names can declare all outputs without reading the
manifest. In this example, `tests/service.cppm` declares `demo.service`, which
defines the mocked type, and `tests/service_mocks.cppm` declares
`demo.service_mocks`:

```bash
gentest_codegen inspect-mocks \
  --compdb build \
  --clang-scan-deps clang-scan-deps \
  --mock-manifest-output gen/service.mock_manifest.json \
  tests/service.cppm tests/service_mocks.cppm \
  -- -std=c++20 -I/path/to/gentest/include

gentest_codegen emit-mocks \
  --mock-manifest-input gen/service.mock_manifest.json \
  --mock-registry gen/service_mock_registry.hpp \
  --mock-impl gen/service_mock_impl.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0000_header.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0001_demo_service.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0002_demo_service_mocks.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0000_header.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0001_demo_service.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0002_demo_service_mocks.hpp
```

### Mock aggregate module

A mock target with a mock definitions module publishes one generated module
that tests import. Codegen writes it when you pass
`--mock-aggregate-module-name` and `--mock-aggregate-module-output`. In a single
run with module inputs, codegen also writes, per input, a `--tu-header-output`
header and a `--module-wrapper-output` copy of the module unit, with the mock
code added to the module that defines each mocked type. The build compiles
those copies in place of the inputs:

```bash
gentest_codegen \
  --compdb build \
  --clang-scan-deps clang-scan-deps \
  --discover-mocks \
  --output-dir gen \
  --tu-header-output gen/tu_0000_service.gentest.h \
  --module-wrapper-output gen/tu_0000_service.module.gentest.cppm \
  --tu-header-output gen/tu_0001_service_mocks.gentest.h \
  --module-wrapper-output gen/tu_0001_service_mocks.module.gentest.cppm \
  --mock-registry gen/service_mock_registry.hpp \
  --mock-impl gen/service_mock_impl.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0000_header.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0001_demo_service.hpp \
  --mock-domain-registry-output gen/service_mock_registry__domain_0002_demo_service_mocks.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0000_header.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0001_demo_service.hpp \
  --mock-domain-impl-output gen/service_mock_impl__domain_0002_demo_service_mocks.hpp \
  --mock-aggregate-module-name demo.mocks \
  --mock-aggregate-module-output gen/demo/mocks.cppm \
  --depfile gen/service_mocks.d \
  tests/service.cppm tests/service_mocks.cppm \
  -- -std=c++20 -I/path/to/gentest/include
```

The aggregate module re-exports `gentest`, `gentest.mock`, and each named module
supplied as an input. The generator lists this output in the depfile.

### External module sources

`--external-module-source=<module>=<path>` tells codegen where a named module's
interface source is. A consumer of an installed mock target may know only
provisional names for the generated module copies; pass them anyway. Codegen
reads each candidate and uses it only when the source declares the module it
needs. Without a mapping, codegen looks for the module interface among the
compilation database's files and in the include directories.

## Validating an artifact manifest

`gentest_codegen validate-artifact-manifest` checks a manifest against the
outputs the build declared. CMake runs it after codegen. This checks the header
registration example above:

```bash
gentest_codegen validate-artifact-manifest \
  --manifest gen/my_tests.artifact_manifest.json \
  --stamp gen/my_tests.manifest.stamp \
  --expected-source tests/cases.cpp \
  --expected-source-kind cxx-header-declaration-registration \
  --expected-scan-slot-kind authored-tu \
  --expected-registration-output gen/tu_0000_cases.header_registration.gentest.cpp \
  --expected-compile-context-id my_tests:tests/cases.cpp \
  --expected-source tests/cases.hpp \
  --expected-source-kind cxx-header-declaration-registration \
  --expected-scan-slot-kind fallback-header \
  --expected-registration-output gen/tu_0001_cases.header_registration.gentest.cpp \
  --expected-compile-context-id my_tests:tests/cases.hpp \
  --expected-depfile gen/my_tests.gentest.d \
  --expected-target-attachment append-generated-source \
  --expected-artifact-role registration \
  --expected-compile-as cxx-header-declaration-registration \
  --expected-requires-module-scan false \
  --expected-includes-authored-source false \
  --expected-replaces-authored-source false
```

- `--manifest`, `--expected-depfile`, `--expected-target-attachment`,
  `--expected-artifact-role`, `--expected-compile-as`, and
  `--expected-requires-module-scan` are required.
- The per-source options pair up by position. `--expected-scan-slot-kind`
  applies to header registration. For module registration, pass
  `--expected-header` per source and `--expected-include-dir`.
- `--compdb <dir>` also checks that each expected source has a compile command.
- On success the command exits with 0 and updates `--stamp`. Otherwise it prints
  the first mismatch, such as
  `sources[0].scan_slot_kind mismatch: expected 'fallback-header', got 'authored-tu'`,
  and exits with 1.

## Limits

Codegen rejects these inputs. [Writing tests](writing_tests.md) and
[Named modules](modules.md) explain the rules for test authors.

- Header registration: an annotation in a `.cpp` file, a case without external
  linkage (`static` or in an anonymous namespace), a non-template case defined
  in a header without `inline`, and a scanned source that imports a named
  module.
- Module registration: cases and fixture types that the module doesn't export.
  The inputs are primary module interface units; a manifest's `partition` is
  always `null`.

## Worker threads

Each `gentest_codegen` process can scan several inputs in parallel.
Use `--jobs=N` to cap its threads or `--jobs=0` to use the available
hardware threads, up to the number of inputs. Without `--jobs`, the
generator reads `GENTEST_CODEGEN_JOBS` and defaults to automatic selection.

CMake defaults to one worker per process because Ninja can already run
several generators at once. For a single target with many inputs, try
more workers. From a configured gentest checkout, run the following.

```bash
cmake --preset=debug-system \
    -DGENTEST_CODEGEN_JOBS=4
GENTEST_CODEGEN_LOG_PARSE_POLICY=1 cmake --build --preset=debug-system \
    --target gentest_codegen_parallel_bench
```

Compare serial and parallel output after building the target above.

```bash
python3 scripts/verify_codegen_parallel.py --build-dir build/debug-system --parallel-jobs 4
```

The verifier disables incremental discovery and checks that a group of
inputs ran with multiple workers. For build timings, configure the worker
count in CMake. The benchmark script checks the requested count against
the build directory before starting.

To isolate a parsing failure, set `GENTEST_CODEGEN_FORCE_SERIAL_PARSE=1`
when running codegen. This leaves parallel output generation enabled.
On Linux, if Clang exhausts the worker stack on deeply nested templates,
configure `GENTEST_CODEGEN_DEFAULT_THREAD_STACK_SIZE` in bytes when
building the generator.

## Reuse discovery after edits

For multi-file header registration, CMake enables incremental discovery by
default. The generator preprocesses each input, skips parsing unchanged
files and checks the combined test list. A scan that receives `-include-pch`
after `--` bypasses reuse. Named-module registration is separate.

```bash
cmake -S . -B build -G Ninja
cmake --build build

# Edit one test, then see which files reused discovery.
GENTEST_CODEGEN_LOG_CACHE=1 cmake --build build
```

If most edits change a shared header, the extra preprocessing can slow
rebuilds. To compare with full discovery, configure a second build.

```bash
cmake -S . -B build-full -G Ninja -DGENTEST_CODEGEN_INCREMENTAL=OFF
cmake --build build-full
```

For out-of-line test bodies, [scan just the declarations](writing_tests.md#scan-just-the-declarations)
to avoid running the generator on body edits altogether.
