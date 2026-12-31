# Measure first builds and rebuilds

## Measure a project using installed gentest

Set `GENTEST_PREFIX` to the install directory containing `bin/gentest_codegen`,
`bin/gentest_supervise` and the libraries. The first build includes generating the mock and
test registrations, compiling the project and linking it. The benchmark
then edits the project and measures each rebuild and test run.

Run from a clean checkout with Python 3.9 or newer, CMake and Ninja.
Choose a new work directory for each run.

```bash
export GENTEST_PREFIX="$HOME/.local"
python3 scripts/bench_developer_cycle.py \
  --work-dir /tmp/gentest-installed \
  --machine-note "Idle machine, default power policy, warm cache"
```

## Measure the cost of building gentest too

Follow the [Linux build requirements](install/linux.md), then point
`--source` at a gentest checkout. The benchmark builds the generator,
runtime libraries and death-test supervisor in separate steps before
building the same project. These timings show what each step costs when
run in sequence. A single parallel build can overlap them.

```bash
python3 scripts/bench_developer_cycle.py \
  --source "$PWD" \
  --work-dir /tmp/gentest-source \
  --cmake-arg="-DLLVM_DIR=$(llvm-config --cmakedir)" \
  --cmake-arg="-DClang_DIR=$(llvm-config --cmakedir)/../clang" \
  --machine-note "Idle machine, default power policy, warm cache"
```

Replace the machine note with the real background load and CPU or power
policy, and use the same LLVM for every run you compare.

The script never edits the checkout given by `--source`. Each sample copies the
workload into `<work-dir>/sample-NN/consumer/` and builds it in its own build
directory. At the end the script prints the median and range of build plus
CTest time for each scenario, and the median time for the first build and test run.

| Option | Default | Meaning |
| --- | --- | --- |
| `--gentest-prefix DIR` | `GENTEST_PREFIX` | Installed gentest package and generator |
| `--source DIR` | off | Build gentest from this checkout instead |
| `--work-dir DIR` | required | Directory for the samples and `results.json`; it must not exist yet |
| `--samples N` | 3 | Number of samples. One sample checks that the harness works; it doesn't establish a performance difference. |
| `--jobs N` | 2 | Parallel build processes |
| `--codegen-jobs N` | 1 | `GENTEST_CODEGEN_JOBS` for the consumer configure (0 = auto) |
| `--build-type TYPE` | `Release` | `Debug`, `Release` or `RelWithDebInfo` |
| `--cc`, `--cxx` | `clang`, `clang++` | Compilers for the build |
| `--cmake-arg=ARG` | none | Extra configure argument; repeat it for more |
| `--allow-dirty` | off | Measure a checkout with uncommitted changes, and record that as a reproducibility limitation. Commit your changes before collecting comparison data. |
| `--machine-note TEXT` | required | Machine conditions recorded with the results |

## The workload

The [example project](../scripts/bench_workloads/developer_cycle/) uses CMake
and ordinary headers. Its nine cases cover a table of boundary
rows, a template type matrix, local fixtures, a shared suite fixture and a
generated mock (`gentest_add_mocks()`). Every case checks an expected result
that the workload states independently. `gentest_discover_tests()` makes each
case its own CTest test, and one run of the whole executable also checks the
shared suite fixture.

## Scenarios and phase boundaries

Each sample runs these scenarios in order. The edits accumulate.

| Scenario | Change | Expected cases |
| --- | --- | --- |
| `cold` | Configure a fresh tree, build gentest if requested, build the workload with its mock, and run CTest. | 9 |
| `no_op` | Build and run the unchanged workload. Any Ninja build action is an error. | 9 |
| `body_edit` | Change an out-of-line case body from `6 + 8` to `5 + 9`; the expected value `14` stays. | 9 |
| `added_case` | Add an annotated declaration to the header and its out-of-line definition. | 10 |
| `added_row` | Add the row `(50, 50)` to the row table. | 11 |
| `production_header_edit` | Rewrite the shared production header from `std::clamp` to the equivalent `std::min`/`std::max`. All test sources and the mock definitions header include it. | 11 |

The `cold` scenario records separate wall times for configuration, each
build step and CTest. Their sum is `adoption_seconds`. The later
scenarios use the normal single build command for the workload, so their
rebuild time includes any CMake regeneration and codegen that Ninja needs.
`developer_loop_seconds` is the workload build plus CTest wall time, for every
scenario.

Each scenario also checks its results; these checks are timed but not counted
in `adoption_seconds` or `developer_loop_seconds`:

- the case list from the test executable (`--list-tests`) and the CTest test
  list (`ctest --show-only=json-v1`) must both match the expected case names
  exactly, including added cases and rows;
- one run of the whole executable must pass.

A failed command, a missing or duplicate case, an empty inventory, or an edit
that triggers no rebuild stops the run. The script then exits non-zero and
keeps the partial results.

From `.ninja_log`, the script also sums the build actions in each category
(CMake regeneration, dependency builds, the `gentest_codegen` build, the
runtime and supervisor builds, mock generation, registration generation and compilation, other
compilation, and linking). Parallel actions overlap, so these sums don't add up
to wall time; the wall times of the timed commands are the end-to-end
measurement.

## Caches and recorded data

Every sample starts without workload objects, generated files or a local
FetchContent dependency directory. Compiler launchers are disabled and
`CCACHE_DISABLE=1` is set. System packages and the OS page cache stay as they
are. The measurement starts from a **cold build tree**, not a cold filesystem
or a machine without LLVM or fmt. Source builds can download fmt if CMake
can't find it locally.

`<work-dir>/results.json` records:

- the harness revision and either the installed package path or the source revision;
- the exact commands and their return codes;
- tool and compiler versions, the selected CMake cache, and dependency versions;
- machine and CPU information, the visible cgroup CPU limit, and load averages
  before and after each scenario;
- the cache policy, the phase wall times, the Ninja actions, the verified case
  names, and any failure.

Each sample keeps its per-command logs in `logs/`. Put the results of a
particular run in the pull request, not in this page.

## Compare two revisions

1. Create clean worktrees of the baseline and the candidate.
2. Run the same script and workload with `--source` pointing at each worktree.
   The results record the harness revision and the measured source revision
   separately, so an older source can be measured with the same harness.
3. Keep the compiler, dependencies, build flags, workload, filesystem and job
   counts the same.
4. Run the timings one after another on the same machine, alternating whole
   baseline and candidate samples, each with a fresh work directory. Record
   the run order and any background load.

Report absolute times, the number of samples and the variation for each
scenario and phase. The speedup is baseline/candidate and the time reduction is
`100 * (1 - candidate/baseline)`. Confirm a change with fresh comparable runs
before you claim an improvement.

## Compare frameworks with headers and modules

The [framework charts](../README.md#build-times) compare five header builds
with two named-module builds on Linux. Use CMake 4.5 or newer, Ninja, Clang,
`clang-scan-deps` and libc++ with its C++23 standard library module.

Install [gentest with public modules](modules.md#build-gentest-with-its-module-interfaces),
fmt, GoogleTest 1.17.0, doctest 2.5.3, Catch2 3.16.1 and Boost.UT 2.3.1.
Use libc++ for all the libraries. Make the installed CMake packages visible
through `CMAKE_PREFIX_PATH` and set `GENTEST_PREFIX` to the gentest install.

```bash
export CXX=clang++
export CXXFLAGS="-stdlib=libc++"

python3 scripts/bench_frameworks.py \
  --gentest-prefix "$GENTEST_PREFIX" \
  --codegen "$GENTEST_PREFIX/bin/gentest_codegen" \
  --count 5000 \
  --shards 8 \
  --groups-per-file 3 \
  --jobs 8 \
  --samples 7 \
  --output build/frameworks.json
```

If you built the host generator separately, pass its path to `--codegen`.

The [benchmark](../scripts/bench_frameworks.py) rotates the build order for
the [equality tests](../scripts/bench_workloads/equality_suite/) and
[mixed tests](../scripts/bench_workloads/mixed_suite/). Each sample starts
with a fresh build directory. Ninja times include compilation and linking,
plus discovery and code generation for gentest. Configuration and test
execution happen outside the timer.

- **Headers** use the framework and standard library headers. gentest scans
  declarations in headers and compiles the test bodies separately.
- **Modules** build the framework and standard library modules during the
  clean build. gentest exports declarations and imports `gentest` and `std`
  in implementation units. With the settings above, generated registration
  files import the test modules and include runtime headers. Boost.UT
  re-exports `std` from `boost.ut`. Both module variants include `<cstdio>`
  in the mixed suite to report which inputs ran.
- **Runners** are prebuilt except for Boost.UT, whose entry point compiles
  with the tests in both modes so it uses the same registry.

After each clean build, the script checks that an unchanged build does no
work. It then times two successive edits separately.

1. **Edit one assertion** (`body`). Ninja recompiles one test file and relinks.
2. **Add one case** (`add`). The script adds an integer equality test to the
   first file of test bodies without moving existing tests. For gentest it
   also adds a declaration to the corresponding header or module interface.
   The timed rebuild includes discovery and registration.

The script checks Ninja's build log and verifies the case names or mixed
test executions after each change. At the default sizes, the equality suite
grows from 5,000 to 5,001 cases and the mixed suite from 288 to 289 executions.
Compare the medians in `median_s` and individual timings in `samples`.

To plot the [one-case rebuilds](../README.md#adding-one-test-case) from the
run above, extract all seven timings per result and render the figure.

```bash
python3 scripts/plot_add_case.py \
  --report build/frameworks.json \
  --csv build/add-case-times.csv \
  --svg build/add-case-times.svg
```

To redraw the published figure, omit `--report` and pass
`--csv docs/images/add-case-times.csv`.

## Compare consumer builds with prebuilt tools

To compare the [equality tests](../scripts/bench_workloads/equality_suite/)
with C++20 headers, install gentest with its generator and set `GENTEST_PREFIX`
to the install directory. Install GoogleTest 1.17.0 with its pkg-config files.
Make fmt, Catch2 3.16.1 and Boost.UT 2.3.1 visible to CMake.
The script fetches doctest.

For a source checkout, replace `--gentest-prefix "$GENTEST_PREFIX"` with
`--from-source`. This builds gentest before timing. To measure that build
too, use the [developer cycle benchmark](#measure-the-cost-of-building-gentest-too).

Run from the repository root with Ninja on your path. Use a fresh checkout
when switching compilers so CMake picks up the new compiler.

```bash
pkg-config --modversion gtest gtest_main

CXX=clang++ python3 scripts/bench_case_layout_scale.py \
  --gentest-prefix "$GENTEST_PREFIX" \
  --layout multi-tu \
  --shards 8 \
  --counts 100,1000,5000 \
  --gentest-layout declarations \
  --gentest-header assertions.h \
  --doctest-repository https://github.com/doctest/doctest.git \
  --doctest-tag v2.5.3 \
  --extra-frameworks catch2 boost_ut \
  --edits \
  --samples 5 \
  --jobs 8 \
  --codegen-jobs 1 \
  --output build/comparison.json
```

Omit either name from `--extra-frameworks` to leave out that framework.
Omit the option entirely to compare gentest, GoogleTest and doctest.
Catch2 uses its prebuilt main library. The script builds the Boost.UT
entry point once before timing.

Before each clean build the script removes the executable, object files and
generated registration sources. It keeps gentest's discovery cache. The timed
build runs the generator, which can reuse test declarations from unchanged
headers, compiles the tests and generated sources, then links the executable.

With `--edits` the script also times an unchanged build, an assertion edit
and a test rename. In the layout above, editing an assertion recompiles one
source file and relinks. Renaming a test changes its declaration and runs
the generator again.

Configuration, framework builds, test execution and inventory checks are
outside the timer.
The script checks every expected name, including the renamed case, and
warns if the unchanged build runs any Ninja commands. The first framework
rotates between samples.

Change one setting per run and give each result a separate output path.

- `--shards` splits cases into groups. In this example each framework compiles
  one test source per group. gentest also compiles a generated registration
  source per group. `multi-tu` links one executable per framework and
  `multi-binary` links one per group.
- `--gentest-layout declarations` scans only the declaration headers via
  `SOURCES` and compiles the bodies in separate `.cpp` files. `inline` (the
  default) puts the bodies in headers and compiles a `.cpp` per group that
  includes its header. `header-only` puts the same bodies in headers and
  compiles only the generated registration sources.
- To measure header costs, change `--gentest-header` from the default
  `test.h` to `assertions.h` for assertions alone or `runner.h` for the
  full runner API.
- `--codegen-jobs` controls workers per generator process. To compare
  incremental code generation, run once with `--codegen-incremental ON`
  and once with `--codegen-incremental OFF`. Omit the option for the
  package default. The JSON records `codegen_incremental_requested` once
  and `codegen_incremental_effective` for each case count. The latter
  tracks `--incremental` in the generated Ninja commands. The harness warns
  if the requested setting differs, for example when each executable has
  only one input.
- Omit both doctest options to use the pinned fork.

In each JSON result, the framework's `median_s` is clean build wall time.
Inspect `noop`, `body` and `declaration` for incremental wall times and
`edge_counts` for the work Ninja performed in each sample. Phase times
sum overlapping Ninja commands and can exceed wall time. The checkout
`sha` identifies the harness. Record the installed revision separately.

### Measure a precompiled header for gentest

Run the command above with `--gentest-pch` and a separate output path.
Compare the two gentest results. Only gentest gets this optimization, so
the GoogleTest and doctest deltas do not compare equivalent PCH settings.

This option requires `multi-tu` and `declarations`. It builds the test
bodies in an object library with a private precompiled header (PCH) for
the selected gentest include. The generated registration sources compile
separately. Clean wall time includes creating the PCH, recorded as
`pch_s`. The harness checks that every clean build compiles all bodies
and one PCH, then each edit reuses the PCH and recompiles one body.

### Compare mixed test suites

To compare mixed tests with C++20 headers, use the
[same framework installations](#compare-consumer-builds-with-prebuilt-tools).

```bash
CXX=clang++ python3 scripts/bench_mixed_suite.py \
  --gentest-prefix "$GENTEST_PREFIX" \
  --shards 8 \
  --groups-per-file 3 \
  --samples 5 \
  --jobs 8 \
  --output build/mixed-suite.json
```

Each [group](../scripts/bench_workloads/mixed_suite/) runs four quantities,
two template types and six other checks. Frameworks can register several
inputs under one name, so the script verifies each input and type as it runs.
Every test body includes the same lightweight reporting call. Execution and
verification happen outside the timer.

The suite uses each framework's parameter and fixture support where available.
doctest uses subcases for the quantities. Boost.UT constructs a local fixture.
GoogleTest and Boost.UT check for a substring with `std::string::find`.
The other frameworks use substring matchers.

The script builds the runners once and rotates the framework order. Each
clean build starts with no object files for the tests and an empty gentest
discovery cache. The timer includes scanning, registration, compilation and
linking. An unchanged build must do no work. Editing an addition assertion
must recompile one source file and relink.

The JSON contains elapsed seconds and counts of build commands for each
sample. Use `median_s` to compare clean builds and assertion edits.

### Measure named-module registration

Use a Linux gentest install built with public modules and the generator.
Set `GENTEST_PREFIX` to that install, and use the same Clang toolchain.

```bash
export CXX=clang++
python3 scripts/bench_module_registration.py --gentest-prefix "$GENTEST_PREFIX"

# Compare the cold build cost and edit times with module reuse enabled.
python3 scripts/bench_module_registration.py --gentest-prefix "$GENTEST_PREFIX" --reuse-modules
```

Each sample builds a fresh copy of the
[two-module project](../tests/cmake/module_registration_cross_primary)
in Release mode with two Ninja jobs and one codegen worker. The script
verifies both case names and runs the suite after every build.

| Scenario | What changes |
|---|---|
| `clean` | Build from scratch. |
| `unchanged` | Build again without edits. |
| `implementation` | Edit a test body in `cases_impl.cpp`. Only that file should recompile before linking. |
| `consumer` | Edit a test body in the module interface. |
| `provider` | Edit the fixture imported by the tests. |

With reuse enabled, both interface edits must reuse the compiled `gentest`
module. The implementation edit must skip registration in either mode.

`wall` times the Ninja build, excluding configure and test execution.
`register` includes any mock checks performed during test registration.
`inspect` counts only separate mock inspection commands.
`compile` sums Ninja's compiler times, including compiled module interfaces.
Commands can overlap. Set `GENTEST_CODEGEN_LOG_PRECOMPILE=1` to see which modules the
generator precompiles during each command.

### Compare headers, named modules and `import std`

To reproduce the [C++23 module comparison](../README.md#editing-multiple-files-in-a-gentest-suite),
use Linux, Ninja, CMake 4.5 or newer, and Clang with a matching
`clang-scan-deps` and libc++ that provides the C++23 standard library module.
Install gentest with [public modules](modules.md#build-gentest-with-its-module-interfaces).
Build the gentest runtime, fmt and the consumer with the same standard library.

```bash
export CXX=clang++
export CXXFLAGS="-stdlib=libc++"

python3 scripts/bench_native_suite.py \
    --gentest-prefix "$GENTEST_PREFIX" \
    --codegen "$GENTEST_PREFIX/bin/gentest_codegen" \
    --groups 24 \
    --jobs 8 \
    --samples 3 \
    --output native-suite.json
```

If you built the host generator separately, point `--codegen` at that binary.
Each group uses the [same declarations and bodies](../scripts/bench_workloads/native_suite/)
for 12 tests, a benchmark and a jitter case. The tests cover parameters,
a suite fixture, a coroutine, exceptions, assertions and matchers.

| Layout | Declarations | Test bodies |
|---|---|---|
| `headers` | Header including `gentest/runner.h` | Ordinary source with standard headers |
| `modules` | Named module interface | Implementation unit with standard headers |
| `modules-std` | Same interface | Implementation unit importing `std` |

Compare `headers` with `modules-std` for the overall difference. Compare
`modules` with `modules-std` to isolate the effect of replacing standard headers.

The JSON field `registration_module` shows how each build compiled the
support code that connects test cases to the runner.

| Value | Registration support |
|---|---|
| `headers` | Each generated file includes the runtime headers. |
| `private` | Each executable compiles its own module. |
| `installed` | CMake compiles the installed module source once for compatible executables in the same build tree. |

Add `--reuse-modules` to measure [module reuse](modules.md#module-build-performance).
On the rename, the benchmark checks that the generator reused the compiled
`gentest` module and discovered only the changed interface again.

Each sample rotates the build order and uses fresh Release builds. After
the clean build, the script rebuilds without changes, edits one test body,
edits every implementation file, then renames one registered test.
`--jobs` sets both Ninja parallelism and the codegen worker count.

Use `wall_s` in the JSON file for elapsed build time. It includes registration,
compilation and linking. Configuration, inventory checks and running the
cases are outside the timer. The file also records compiler settings,
object counts and summed action times. Parallel actions overlap.

### Build several test executables

Use the Linux toolchain and installed package from the C++23 comparison
above. The [project](../scripts/bench_workloads/module_targets) builds ten
executables from the [mixed tests](../scripts/bench_workloads/mixed_suite/).
They all share a fixture definition.

```bash
export CXX=clang++
export CXXFLAGS="-stdlib=libc++"

# Use the same compiler for discovery and compilation.
unset GENTEST_CODEGEN_HOST_CLANG
python3 scripts/bench_module_targets.py \
    --gentest-prefix "$GENTEST_PREFIX" \
    --codegen "$GENTEST_PREFIX/bin/gentest_codegen" \
    --jobs 8 16 \
    --codegen-jobs 2 \
    --samples 3 \
    --output module-targets.json
```

Compare the first executable with the second to see how much work the
compiler reuses. A fresh build directory measures all ten together, then
a rebuild without edits, a single assertion edit and a shared fixture edit.
The timer covers Ninja through linking. The script checks which files
rebuilt and runs the tests outside the timer.

| Layout | Test interface | Implementation |
|---|---|---|
| `full` | Imports `gentest` | Imports `gentest` |
| `body` | Declarations only | Imports `gentest` |
| `assertions` | Declarations only | Imports `gentest.assertions` |

All implementations import `std` and include `<cstdio>` to record which
cases ran. The default two interfaces per executable use registration headers.

To measure registration reuse, build and install gentest with Clang 21 or
newer and add `--shards 12` to the command above. The script checks that
the first executable compiles the registration module and the second
reuses it. Changing the C++ standard or exception mode requires a separate
compilation.

## Other measurement scripts

| Script | What it measures |
| --- | --- |
| `scripts/bench_compile.py` | In an existing build tree: the `gentest_codegen` build, each generation target with its prerequisites and each test target build; writes `compile_bench.json` |
| `scripts/bench_compare.py` | Compares the `bench_compile.py` results of two build directories or presets side by side, running it where needed |
| `scripts/bench_clean.py` | Configures a clean build directory and runs `bench_compile.py` |
| `scripts/bench_case_scale.py` | Rebuild time of a one-file test project as the number of cases grows, against GoogleTest and doctest |
| `scripts/bench_case_layout_scale.py` | The same total number of cases spread over several source files or several test executables |
| `scripts/bench_release_e2e_compare.py` | Release build time of representative test executables against a base ref, excluding the `gentest_codegen` build |
| `scripts/profile_codegen.sh` | CPU profile (`perf`) and peak memory of every `gentest_codegen` run in a build |

Each script's `--help` lists its options.
