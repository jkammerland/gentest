# CTest integration

Register each case as a CTest entry to run cases in parallel, select a group
by label or rerun only the failures. Add `gentest_discover_tests()` after
code generation on your [test target](writing_tests.md#a-first-test-file).

```cmake
include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(my_tests cases.hpp)
target_compile_features(my_tests PRIVATE cxx_std_20)
target_link_libraries(my_tests PRIVATE gentest::gentest_main)
gentest_attach_codegen(my_tests)
gentest_discover_tests(my_tests)
```

Build the executable, inspect the registered names with `-N`, then run them.

```bash
cmake --build build
ctest \
  --test-dir build \
  -N
ctest \
  --test-dir build \
  --parallel 4 \
  --output-on-failure
```

Discovery reads the executable's [JSON inventory](test_inventory.md).
Only cases compiled into that configuration appear. Each entry starts a
separate process. To repeat cases with shared in-memory state, use the
[runner's repeat option](runner_workflows.md#shuffle-and-repeat).

## Choose which cases to run

After [building the metadata example](test_selection.md), run these from
the repository root to select cases by label or name.

```bash
ctest --test-dir build/metadata -L '^fast$'
ctest --test-dir build/metadata -R '^metadata/plain$'
```

Each case tag becomes a label with its original spelling. To add
project-wide labels, use `PROPERTIES LABELS "project;unit"`. Existing
case labels stay. See [CTest workflows](runner_workflows.md#ctest-workflows)
for reruns and repetition.

## Register a subset

Use `TEST_FILTER` when only part of the executable belongs in the CTest
inventory. Replace the unfiltered discovery call with a filtered one.

```cmake
gentest_discover_tests(my_tests
    TEST_FILTER "unit/*"
    TEST_PREFIX "project/"
    FAIL_ON_EMPTY)
```

The [wildcard pattern](test_selection.md#previewing-a-selection) matches
the original case name before any prefix or suffix. Here `unit/add` becomes
`project/unit/add`. `FAIL_ON_EMPTY` catches a misspelled pattern at discovery.
A test marked `skip` counts as registered, except for skipped death
tests, which discovery omits.

For different settings on different groups, make separate calls with
disjoint filters. Overlapping calls register the same case more than once.

To pass options **when each entry runs**, use `EXTRA_ARGS`. If runtime
exclusions or tag filters remove the registered case, CTest reports a skip
(exit 77). Add `--fail-on-empty` there to fail the entry instead. Leave the
exact case name and skip code to discovery. A missing or changed ordinary
case cannot silently select a different case by suffix.

## Death tests

Discovery runs each [death test](death_tests.md) through
`gentest_supervise`. It inserts `death/` after any `TEST_PREFIX`.
Filter by the original name even when the displayed CTest name starts
with `death/`.

```cmake
gentest_discover_tests(my_tests
    TEST_FILTER "parser/rejects_negative_length"
    DEATH_EXPECT_SUBSTRING "negative length"
    DEATH_TIMEOUT_MS 5000
    DEATH_INACTIVITY_MS 1000)
```

This checks for the message on stdout or stderr, limits total runtime
to five seconds and allows one second without progress. The settings
apply to every death test registered by that call.

## Share a service across CTest entries

Use a fresh [worker per case](process.md) if one case can change another's
results. Keep ordered steps such as connect, update and verify in one case.

When independent clients can share a service, use a **CTest fixture** to
schedule setup and cleanup around them. Here a single request slot also
requires a resource lock so clients cannot use it concurrently.

```cmake
gentest_discover_tests(service_tests
    TEST_FILTER "service/start"
    FAIL_ON_EMPTY
    PROPERTIES FIXTURES_SETUP worker TIMEOUT 20)
gentest_discover_tests(service_tests
    TEST_FILTER "service/client/*"
    FAIL_ON_EMPTY
    PROPERTIES FIXTURES_REQUIRED worker RESOURCE_LOCK mailbox TIMEOUT 15)
gentest_discover_tests(service_tests
    TEST_FILTER "service/stop"
    FAIL_ON_EMPTY
    PROPERTIES FIXTURES_CLEANUP worker TIMEOUT 15)
```

Selecting a single client with `ctest -R '^service/client/first$'` also
schedules setup and cleanup by default. If setup fails, CTest skips the
clients. Cleanup still runs after a failed setup or client.

**Keep the service owner outside the setup process.** A controller can
launch CTest and retain the handle to
[`gentest_supervise run`](process.md#supervise-a-standalone-program).
Give the entries a fresh shared directory for each run.

1. Setup asks the controller to launch the service. Publish its endpoint
   only after readiness.
2. Clients read that endpoint from the shared directory.
3. Cleanup requests a stop and waits a bounded time for confirmation.
   Make it safe to repeat after partial setup.

If CTest is killed, cleanup may never run. Have the controller request a
stop on CTest exit and keep a work deadline on the supervisor in case the
controller also exits. See [cleanup limits](process.md#what-cleanup-covers).

## Discovery modes

By default, `POST_BUILD` lists cases as soon as the executable links.
A discovery failure fails the build. When the executable can run only in
the test environment, defer discovery until CTest starts.

```cmake
gentest_discover_tests(my_tests
    DISCOVERY_MODE PRE_TEST
    DISCOVERY_TIMEOUT 15)
```

`PRE_TEST` refreshes a missing or outdated list. `DISCOVERY_TIMEOUT` limits
listing in seconds (default 5). Set
`CMAKE_GENTEST_DISCOVER_TESTS_DISCOVERY_MODE` to change the default mode.

For multi-config builds, use `ctest -C <config>` to select the matching
list. An entry named `<target>_NOT_BUILT` means you need to build the
target first.

For [cross builds](buildsystems/host_toolchain_sysroots.md), discovery
and execution both honor `TEST_LAUNCHER` followed by
`CROSSCOMPILING_EMULATOR`. Set `GENTEST_SUPERVISE_EXECUTABLE` if the host
supervisor is outside the host codegen directory and search path.

## Use CMake’s built-in discovery

For ordinary tests with one name per line, CMake 4.4 and later can register
the [runner’s selection](test_selection.md#previewing-a-selection) directly.
Use this in place of `gentest_discover_tests(my_tests)`.

```cmake
discover_tests(COMMAND my_tests
    DISCOVERY_ARGS --list-selected --kind=test
    DISCOVERY_MATCH "^(.+)$"
    TEST_NAME "\\1"
    TEST_ARGS "--gentest-run-exact=\\1" --skip-return-code=77
    TEST_PROPERTIES SKIP_RETURN_CODE 77)
```

[CTest](https://cmake.org/cmake/help/latest/command/discover_tests.html)
lists the tests when it starts. Use `gentest_discover_tests()` for automatic
tag labels, supervised death tests or names containing line breaks.

## Arguments

| Task | Argument |
| --- | --- |
| Change entry names | `TEST_PREFIX` and `TEST_SUFFIX` surround the case name. |
| Set the directory for listing and running | `WORKING_DIRECTORY` defaults to `CMAKE_CURRENT_BINARY_DIR`. |
| Pass options only to the listing command | `DISCOVERY_EXTRA_ARGS` follows `--list-json`. |
| Pass options to registered commands | `EXTRA_ARGS` accepts runner options such as `--no-color`. A fixed JUnit path gets overwritten. See [reports from CTest runs](reports.md#reports-from-ctest-runs). |
| Apply CTest settings to every entry | `PROPERTIES` takes name and value pairs. |
| Read registered names in a CTest script | `TEST_LIST` selects a variable, default `<target>_TESTS`. |

### The test list variable

Read `TEST_LIST` from a script loaded through `TEST_INCLUDE_FILES`.
The variable becomes available when CTest reads the generated file,
after CMake configuration. Names containing `[` or `]` or ending in a
backslash are omitted from this variable because CMake lists cannot
represent them reliably. CTest still registers those entries.
