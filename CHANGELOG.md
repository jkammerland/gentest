# Changelog

## 2.6.0 - 2026-12-20

### Added

- [CMake’s built-in discovery](docs/discover_tests.md#use-cmakes-built-in-discovery)
  can register ordinary tests with CMake 4.4 or newer. Use
  `gentest_discover_tests()` for automatic labels and supervised death tests.
- [`LINKED_WHOLE_ARCHIVE`](docs/writing_tests.md#tests-in-a-library) in
  `gentest_attach_codegen()` states that a static library with tests is linked
  whole. CMake warns about static libraries whose tests the linker drops.
- [`gentest::xfail()`](docs/benchmarks.md#when-a-measurement-fails) works in benchmarks and jitter
  tests. An unexpected pass fails the run, as in ordinary tests.
- `.invokes()` accepts member function and data member pointers, `co_return`
  accepts a braced list, and tests can take a fixture as
  `std::shared_ptr<const T>`.

### Changed

These changes can alter the result of an existing suite:

- A test that ends the process with `std::exit()` fails the run with status 1,
  and the runner names the test and lists its recorded failures. `std::exit(0)`
  used to hide those failures and the tests that never ran.
- [Expectations on methods that a mock does not intercept](docs/mock_generation.md#select-the-method),
  such as inherited non-virtual methods, are errors: `EXPECT_CALL` does not
  compile and `gentest::expect()` fails the test. They used to have no effect.
- `.with(number)` fails when an integral parameter type would lose bits or a
  fraction, such as 300 for a `std::uint8_t` or 1.9 for an `int`. A truncated
  argument used to match.
- Attributes supplied by a macro register their tests and shared fixtures, and
  so do tests in listed headers that are precompiled or on a system include
  path. These tests were left out without a message.
- `gentest::awaitable` is `[[nodiscard]]`, so a forgotten `co_await` gives a
  compiler warning.
- Local objects of a canceled or stuck async test are destroyed before its
  fixtures are torn down, unless the test has called `gentest::current_context()`.
  If the test body joins a thread, the body must also stop it. A `tearDown()`
  that stops the thread now runs too late, and the run hangs.
- Some test names change: adjacent and raw string literals in names are joined
  and decoded, and floating-point ranges end at exactly the written value. In an
  attribute list written by a macro, a macro for a string or character literal
  now gives the literal, not the macro's name. Macros that expand to nothing no
  longer appear in names.
- Allure keeps dots in program names, so the history of `core.unit` starts
  again and no longer mixes with `core.perf`.

Other changes:

- CTest discovery reads large inventories faster, especially with CMake 4.5.
  Single-config builds share one compilation database across test targets.
- Repeated log writes and rerun hints for large numbers of failures require
  less work.

### Fixed

- A failed CTest discovery can no longer leave a partial test list for the
  next run. Installed tools are found when the data directory is absolute.

Runner and reports:

- Results and log messages from before a crash or hang reach redirected
  output. Relative report paths refer to the directory in which the run
  started, and a report or listing that cannot be written fails the run.
- Shared fixtures, benchmarks and jitter tests report every recorded failure
  instead of one. `EXPECT_EQ` and similar checks with a formatted message
  compare their operands once.
- A slow first call no longer ends benchmark calibration early, and per-call
  jitter overhead counts one clock read instead of two.
- Markdown, CSV, SVG and Allure output stay readable when names contain
  markup, control characters or malformed UTF-8.
- An executable and a shared library with hidden visibility can use the same
  shared fixture. `?` in `--filter` matches one UTF-8 character.
- With libassert, an `ASSERT` that fails in a function called by an `EXPECT`
  operand stops the test. Messages no longer contain colour codes.

Async tests, processes and watchdogs:

- Async tests keep temporary arguments alive through suspension. Canceled
  tests honor `keepOnFailure()` for temporary directories.
- Failed shared fixture construction can log during destruction without
  aborting the test binary.
- In builds without exceptions, `gentest::skip()` in an async test reports its
  reason. A skip after a suspension no longer uses freed memory, and a skip no
  longer ends optimized test programs on macOS.
- A worker that has started but has not yet called `use_context()` no longer
  aborts the run when its test is canceled. Awaiting a consumed operation again
  reports the mistake instead of crashing.
- `when_all()` and `when_any()` name the exception that a stuck wait was
  hiding. The live view leaves the output of synchronous tests and the terminal
  cursor intact.
- Large suites of very short tests no longer overflow the notification queue
  under a watchdog, and progress in a tight loop no longer fails a death test.
- `gentest::Process` launches the child before its constructor returns.
  Timed-out death tests print the end of the child's output, and capturing it
  no longer limits the child to about 30 MiB/s.
- A child stops when its supervisor is killed, also with an unlimited
  descriptor limit. Native notification sinks report a lost monitor and can be
  destroyed after `fork()`.
- When a Linux watchdog fails, the notification sink in the watched process
  reports `transport_error` at once. A run that handles the stop request is no
  longer killed while it waits for the failed monitor.
- A `NotificationObserver` that falls behind slows the producer down instead of
  failing the watchdog, so large suites of short tests also pass with an observer
  attached. The Linux watchdog names the cause when observation fails.
- The Linux watchdog preserves progress labels when a subject returns to a
  previous label. Process supervision bounds waits by the earliest deadline.

Assertions and mocks:

- Relative comparisons with `Approx` include decimal tolerance boundaries.
  `Near` accepts equal infinities, comparison checks accept bit-fields, and
  volatile and member pointers no longer print as `true`.
- Mocks reject temporary values in `returns_ref()` and leave ordinary boolean
  assertions available. They intercept protected virtual methods and those of
  protected and private base classes, and `EXPECT_CALL` works for them by name.
- `.with(pointer)` on a smart-pointer parameter compares the pointer instead of
  taking ownership, which caused a double free. A class with its own `==` for the
  pointer still uses that comparison.
- `.with(text)` and `.returns(text)` copy text for standard strings and
  `std::filesystem::path` right away, so later changes to the caller's buffer
  have no effect.
- A test that calls `gentest::skip()` is reported as skipped even if a mock
  still expects calls.
- Mocks compile for many more classes: `const` by-value parameters, defaults
  such as `Color::Red`, `5ms` and `T{}`, partly overridden overloads, methods
  shared by two bases, concepts, inherited and passkey constructors, `va_list` on
  Linux, class-specific `operator new` and more kinds of template arguments.
  Codegen warns when it has to omit a member or a default argument. See the
  [limitations](docs/mock_generation.md#limitations).

Code generation and builds:

- Integer parameter ranges accept zero with a suffix and preserve numeric
  character values. Integer linspace keeps adjacent large values distinct, and
  integer `geom` and `logspace` are exact for whole-number arguments.
- In an attribute list written by a macro, a value uses the macro definitions in
  effect at the test, even if the same header redefines them later.
- Quoted entries in a template parameter pack row, such as
  `template(Ts, (int, "std::pair<int, long>"))`, name the type or value. They
  used to generate code that did not compile.
- `target_precompile_headers()` works on targets with attached codegen.
  Codegen waits for linked libraries, including the targets that build imported
  ones, so they can generate headers that the tests include.
- Mock definitions can be in a directory whose path contains a comma.
- Test files with thousands of cases compile with Clang, and Windows builds
  with many test files stay below the command-line limit.
- CMake warns about sources added after `gentest_attach_codegen()` and about
  unknown arguments. The function can be called from another directory than the
  one that created the target.
- A package installed in one configuration works in projects that use others.
- Builds stay up to date through symlinks and after a header is replaced.
  GCC-only options no longer stop codegen, and generated code compiles with
  `-Wconversion` and `-Wuseless-cast`.
- Suite and global fixtures on class templates, and fixture types without a
  usable name, are reported at the declaration.
- Bazel keeps repeated two-token flags and finds workspace-relative mock
  headers.
- The clang-tidy plugin loads in LLVM release archives and in optimized builds
  with Homebrew's LLVM. clang-tidy no longer reports findings in generated mocks,
  and mocks of classes with deprecated methods build with `-Werror`.

## 2.5.0 - 2026-12-19

### Added

- [Bazel mocks](docs/buildsystems/bazel.md#mocks) accept `support_hdrs` to
  list the headers included by mock definitions. Omit it to keep automatic
  discovery (#467).

### Changed

- Including `gentest/test.h` pulls in fewer headers. For the full notifier
  and watchdog APIs, include `gentest/notification.h` (#463).
- Ninja Multi-Config builds filter compile commands once per configuration
  across test targets (#462).
- Code generation reuses source paths when grouping tests for registration
  (#464).
- Jitter tests release raw samples after reporting each case, reducing peak
  memory use in suites with many cases (#465).
- The async runner handles completed tests without repeatedly scanning
  the entire group (#466).

### Fixed

- Header registration ignores imports in inactive preprocessor branches,
  including conditions set by configuration headers (#461).
- Code generation detects duplicate test names even when both declarations
  appear on the same source line (#460).
- Fail-fast cancellation preserves completed async results when a worker
  releases its test context (#466).
- Bazel mock generation preserves nested public header paths (#467).
- Codegen parallelism checks run fresh scans with the requested worker
  counts. Build benchmarks reject counts that disagree with the CMake
  configuration (#459).

## 2.4.0 - 2026-12-18

### Added

- Test bodies that only need assertions can [import `gentest.assertions`](docs/modules.md)
  without importing the full runner API (#423).
- [`parameter_rows`](docs/parameters.md#rows-instead-of-combinations) pairs
  inputs with expected results and generates one test per row (#433).
- [`current_context()` and `use_context()`](docs/logging_and_threads.md)
  let a worker thread report assertions and logs to the test that started it
  while the returned guard is in scope (#434).
- [`gentest_codegen`](docs/codegen_artifact_protocols.md#header-registration)
  accepts `--output-dir` and `--input-kind` for direct invocations (#435).

### Changed

- CMake reuses discovery results for unchanged files by default when scanning
  multiple inputs for header registration. Meson and Xmake do the same for
  header-only suites with multiple headers (#415, #418).
- Xmake skips header registration and mock generation on unchanged builds
  and detects generator replacements within the same second (#414, #446).
- [CMake module builds](docs/modules.md#module-build-performance) can share
  the compiled `gentest` module between discovery and the tests. Compatible
  executables can also share registration code in large suites (#441, #443).
- The [build comparisons](README.md#build-times) cover clean builds and
  rebuilds across five frameworks, including header and module layouts
  (#445).

### Fixed

- CMake and Xmake remove obsolete generated registrations when inputs
  leave a suite, preserving files you edited (#443, #444).
- Meson tracks the headers a suite actually uses. Meson and Bazel also
  track the private headers generated for mocks (#443).

### Deprecated

- The [older header registration names](DEPRECATIONS.md) in Bazel, Meson,
  Xmake and `gentest_codegen` remain available until 3.0 (#428, #429, #431).

## 2.3.0 - 2026-12-13

### Changed

- The optional recording adapters now use Glaze 9.1.0 and cbor_tags 0.29.0
  in the vcpkg overlays and example project. The CBOR adapter no longer
  pulls in tl-expected (#410).
- The guides include runnable examples for selecting and replaying tests,
  writing coroutine tests, supervising processes and comparing benchmarks.
  The documentation index groups guides by topic (#401–#407).

## 2.2.0 - 2026-12-12

### Added

- `gentest::capture_output` captures stdout and stderr separately around a
  synchronous call, including nested calls on the same thread (#380).
- `gentest_supervise run` starts a standalone helper, waits for readiness and
  enforces startup, work and cooperative shutdown deadlines (#382, #384).
- `gentest::Process` owns child processes in synchronous and async tests on
  Linux, macOS and Windows. Configure the working directory, environment and
  standard streams, capture bounded output and inspect cleanup errors alongside
  the child's exit status (#385, #386).
- Native notification channels and watchdogs enforce startup, progress, work
  and cleanup deadlines on Linux, macOS and Windows (#388).
- The repository’s Bazel, Meson and Xmake builds expose standalone process
  and native notification libraries alongside the CMake targets.

### Changed

- The [CTest guide](docs/discover_tests.md#share-a-service-across-ctest-entries)
  explains how to share a supervised service across independent tests (#387).

## 2.1.0 - 2026-11-26

### Added

- `gentest::TemporaryDirectory` gives each invocation a private scratch directory
  with automatic cleanup and optional retention on failure (#372).
- Named `parameters_pack` rows use stable string IDs in case names, exact
  selectors, CTest discovery, JUnit, and rerun commands (#373).

### Changed

- The QEMU mock test groups reuse a shared target runtime and fmt build (#371).

### Fixed

- The built-in Windows runner preserves Unicode in case selectors, rerun
  commands, and report paths (#373).

## 2.0.0 - 2026-11-19

### Upgrading

- Regenerate and rebuild with matching 2.0.0 codegen, headers, and runtime; 1.x generated sources are not compatible.
- Rename `async_test<T>` to `gentest::awaitable<T>`. Custom awaiters passed to timed waits need no gentest-specific members.
- Remove `suite("...")` from namespaces: the namespace path is always the suite. Group cases with `test("...")` names or separate test executables instead, or rename the namespace to the suite name you want.
- Add `FILE_SET gentest_explicit_mock_defs DESTINATION include` when installing `gentest_add_mocks()` targets.
- Review nice-mode mocks that relied on ignored extra calls, and shared fixtures expected to set up when unused.
- Drop `GENTEST_USE_BOOST_JSON` and the `allure-boost-json` vcpkg feature; Allure output no longer needs them.
- Update scripts that read `gentest_discover_tests()` registrations, for example through `ctest --show-only=json-v1`. Ordinary entries now run `<exe> --gentest-run-exact=<case> --skip-return-code=77` instead of `--run=<case>`. `--run` still works when you call the runner yourself.
- Empty `--allure-dir` before a run whose report should not include earlier results; runs no longer remove them.
- `OUTPUT`, `NO_INCLUDE_SOURCES`, `--output`, `--template`, `--no-include-sources`, `GENTEST_NO_INCLUDE_SOURCES`, and `EXPECT_SUBSTRING` fail with an error saying they were removed in gentest 2.0.0. Every 1.x release rejected them too; [DEPRECATIONS.md](DEPRECATIONS.md) lists their replacements.

### Breaking changes

- User-defined `tag("label", ...)` replaces the `fast`, `slow`, `linux` and `windows` attributes. Owner metadata no longer creates an implicit tag.
- Death-test behavior uses `Case::is_death` and the inventory `is_death` field, independently of user tags; a tag named `death` is an ordinary label.
- Async cases, helpers, and fixture hooks return `gentest::awaitable<T = void>` instead of `async_test<T>`.
- Timed waits take ordinary C++ awaiters; the 1.x timed-wait hooks on gentest's awaitables (`gentest_async_wait_supported`, `await_suspend_with_token`, `cancel_wait`) are removed.
- `when_any`, `wait_for`, and `wait_until` require exceptions; `awaitable` and `when_all` do not.
- Generated registration code requires case API version 7 (`GENTEST_CASE_API_VERSION`), up from 4 (#238, #299).
- Shared suite and global fixtures set up on first use by a selected case, not at the start of the run (#240).
- Nice-mode gentest mocks fail calls beyond a method's expectations, including `.times(0)` (#261).
- Changing gentest mock configuration after its first call or verification records a test failure (#238).
- `gentest_add_mocks()` uses `DEFS` in place as public headers of the mock target instead of copying them (#239).
- Installing a mock target whose `DEFS` are headers requires its new `gentest_explicit_mock_defs` file set.
- A `HEADER_NAME` with the same include path as a `DEFS` file is rejected.
- `DEFS` are included by their path relative to the current source or binary directory, or to the new `BASE_DIRS` argument.
- Two mock targets used by one test must not spell different `DEFS` files by the same include path; configure fails if they do.
- JUnit reports blocked cases as `<error>` and Allure as `broken`, instead of skipped.
- Duplicate single-valued runner options, `--repeat` outside 1..1000000, `--bench-epochs=0`, and `--jitter-bins` above 10000 are errors.
- `EXPECT_NO_THROW` / `EXPECT_THROW` macros (and `ASSERT_` forms) reject a lambda argument at compile time; pass a statement, or call `(EXPECT_NO_THROW)(fn)`.
- `when_all` and `when_any` are class templates used through deduction; they can no longer take explicit template arguments or have their address taken.
- Explicit stop-token overloads of `sleep_for`, `yield`, `event.wait`, and `future.wait` require exceptions.
- `--quiet-clang` / `QUIET_CLANG` no longer hides parse errors; a file that fails to parse fails codegen.
- Numeric `range` / `linspace` bounds must be numeric literals; a mocked method named `mock` and template tests without a full `template(...)` set are rejected.
- The namespace attribute `suite("...")` is removed and codegen rejects it; a case's suite and name prefix are always its namespace path.
- `GENTEST_USE_BOOST_JSON` and the `allure-boost-json` vcpkg feature are removed; `--allure-dir` always writes results.
- Allure results drop the non-standard `time` field; use `start` and `stop`.
- Allure `metrics` attachments of bench and jitter cases drop the `*_ns_per_op` keys; read `*_ns_per_call` (the same values) or `*_ns_per_item` instead.
- Allure file names start with a per-run token, and a run no longer removes results that earlier runs left in `--allure-dir`.

### Added

- Run death tests with `gentest_supervise` from CTest, Bazel, Meson, Xmake, or the command line.
- `when_all` and `when_any` compose awaitables, returning an owning tuple or variant after joining every input.
- Custom callback awaitables with typed, move-only results that resume on the owning test runner.
- Sixteen runnable async examples in eight stages.
- Failure messages show formatted values and the first mismatch for containers, strings, tuples, optionals, and variants (#243).
- `diagnostic_context(...)` scopes label failures with helper-call and loop context (#243).
- `gentest/matchers.h` shares matchers between assertions and gentest mocks, with `expect_that`, `require_that`, and `ElementsAre` (#243).
- gentest mock failures name the expectation's declaration location (#243).
- Tag selection with `--tag`, `--exclude-tag`, `--exclude`, and `--list-tags` (#240).
- CTest discovery adds case tags to CTest `LABELS` (#240).
- `--output=full|compact|failures-only` and `--log-output=all|failures` (#242).
- `--break-on-failure` stops in a debugger at the failing assertion (#242).
- Failing cases print a shell-quoted command that reruns exactly that case (#242).
- Repeated shuffled runs print each iteration's seed and replay command (#242).
- `--skip-return-code=N` sets the exit status when every selected case skips (#238).
- Progress notifications and watchdogs: `gentest::notifications` and Linux-only `gentest::notifications_linux` (#209).
- Opt-in framework progress events through `RunConfiguration`, `FrameworkEventVisitor`, and `currentNotifier()` (#210).
- Experimental, opt-in Linux network harness (`GENTEST_BUILD_HARNESS=ON`); not installed.
- Linux first-use guide and developer build measurements (#237, #241).
- `RunConfiguration::suspendProgressInterval` limits framework progress records per subject (1 ms default).
- `gentest_add_mocks(... DEPENDS ...)` is documented for ordering mock codegen after generated inputs.
- `gentest_link_mocks()` is public API: it links mock targets into a test target before or after `gentest_attach_codegen()`.
- Allure results carry `uuid`, `historyId`, `fullName`, `stage`, `start` / `stop`, and framework, language, and tag labels, so reports show durations, timelines, tags, and history.
- Allure results are named after their program (`<program>:<case>`, plus a `parentSuite` label), so same-named cases of different programs stay apart.
- `GENTEST_USE_INSTALLED_PACKAGE_HELPER` installs with a separately installed `target_install_package` instead of the bundled copy.
- Any number of executables, shards, or per-case CTest runs can share one `--allure-dir`.
- Allure results list every failure in `statusDetails.trace` and carry `requirement` labels.

### Changed

- Nested awaitables and built-in waits inherit cooperative cancellation; explicit stop tokens override it.
- Deadline waits request stop on timeout and join the operation, so cleanup can extend past the deadline.
- Discovered cases report runtime skips to CTest with exit code 77 (#238).
- Death tests require termination inside the case body. An exit in an argument factory, a normal return, or an earlier failed expectation fails the test (#328, #336, #345).
- `Approx` defines exact equality, signed zero, NaN, infinity, and zero tolerance (#238).
- Successful runs that execute no cases write a fresh zero-test JUnit report (#238).
- Benchmark and jitter loops call a body-only generated entrypoint (#299).
- Full CI runs the QEMU and libassert test jobs in parallel (#300).
- gentest mock calls dispatch about twice as fast.
- JUnit `time` is written as a fixed-point decimal, independent of locale.
- Runs that fail before executing any case replace a stale JUnit report.
- Mock codegen is ordered after linked library targets and after the `DEFS` files.
- `gentest_attach_codegen()` exports compile commands for its target without `CMAKE_EXPORT_COMPILE_COMMANDS`.
- The release workflow checks for a dated changelog heading and packages once before pushing the tag.
- The JSON encoder shared by every report is about ten times faster on ASCII text and three times faster on UTF-8.
- Allure writer tests run in every CI job; `GENTEST_ENABLE_ALLURE_TESTS` defaults to `ON`.
- Codegen precompiles named modules into a fresh directory per run and removes it after; `GENTEST_CODEGEN_KEEP_MODULE_CACHE=1` keeps it.
- Codegen precompiles each external module once per run instead of once per importing source.
- The bundled `target_install_package` is updated from 7.1.0 to 7.5.0.

### Deprecated

- Member tests (annotated member functions) are deprecated; write free functions that take their fixtures as parameters.

### Fixed

- Generated tests call the annotated overload. Codegen diagnoses named parameter rows that would put a value in the wrong argument slot (#332).
- Ordinary CTest entries run their exact discovered case and fail if it disappears or becomes a death test. Filtered entries skip unless `--fail-on-empty` is set (#331, #341).
- Local fixture cleanup preserves failures after a skip, and shared fixture destruction and stop callbacks retain their reporting context (#334, #343, #347).
- Benchmarks and jitter tests stop on the first failed call, retain its diagnostic, and omit invalid timing samples (#329, #342).
- Bazel discovers annotated headers through package-relative include paths and external repositories. Xmake resolves mock module output in absolute directories and finds shared fmt in a private SDK (#333, #337, #340, #344).
- Release archives preserve Git blob contents and executable modes across time zones and checkout line-ending settings (#327).
- `gentest_attach_codegen()` and `gentest_add_mocks()` no longer skip or misclassify files with more than one dot in their names, such as `more.cases.hpp` or `my.tests.cppm`.
- A mock target with module `DEFS` in the source directory configures when the build directory is inside the source tree (`cmake -S . -B build`), instead of failing with "Base directories in file set cannot be subdirectories of each other".
- CMake rejects helpers from a second Gentest copy before they can replace the selected helpers, preventing mixed source runtime and installed-package integration (#320).
- Codegen depfiles escape literal dollar signs (#213).
- Stale and competing async callbacks can no longer publish into a later suspension.
- Coroutine frames and composition inputs stay alive during reentrant stop callbacks.
- Fetched static fmt is built position-independent for the clang-tidy plugin.
- An unmet mock expectation in a bench or jitter body fails the case instead of terminating the run (#262).
- A production header using only `#pragma once` can be included alongside the mock header that mocks it (#239).
- Very large durations and time points saturate instead of overflowing into an immediate timeout (#248).
- `--fail-fast` no longer hangs when a case polls with `yield()` (#263).
- Completed waiter tokens are pruned, bounding memory in long async cases (#264).
- Measured runs whose matches are all excluded death tests rewrite stale reports (#252).
- Per-translation-unit test registrars have internal linkage, so linked codegen targets keep their cases (#260).
- Codegen no longer emits reserved identifiers into user code (#267).
- Generated mock signatures globally qualify every nested name (#265).
- Generated mocks keep `noexcept(expr)` on class template specializations (#266).
- Generated mocks handle function-pointer and array-reference parameters and returns (#276).
- `--filter` and `--exclude` match names containing a literal `*`.
- Compile flags containing ` || `, ` && `, ` | ` or ` ; ` no longer truncate the codegen compile command.
- Quotes and `//` in skipped or commented text, and `inline` member tests, no longer hide later test attributes.
- Global-namespace fixtures, `long double` / hex / exponent axis bounds, and string parameter escapes generate correct code.
- Template tests bind fixture parameters to their template arguments, and member template tests keep their method name.
- Benchmarks returning a reference no longer copy the result inside the timed loop.
- Duplicate display names are rejected, and placeholder-like text in names or parameters is left intact.
- Module sources with `/*` or `//` inside string literals are recognised; `.inl`, `.ipp`, and `.tpp` headers can be scanned alone.
- gentest mocks distinguish methods of different base classes instead of sharing one expectation slot.
- gentest mocks compile for parameters without `operator==`, abstract parameter types, non-default-constructible returns, overloads, and parameter packs.
- `.with()` owns text arguments and compares `const char*` by content; stateful and out-parameter `invokes` actions work.
- Generated gentest mocks compile with GCC for inherited virtual methods, and with parameters named `token`.
- The gMock and Trompeloeil backends' default-argument overloads forward move-only and rvalue arguments.
- The fmt-message assertion overloads compile and report the caller's location.
- `EXPECT_THROW` works without RTTI, byte pointers print as addresses, and `record_cbor.h` compiles without exceptions.
- Public headers compile after `<windows.h>` defines the `min` and `max` macros without `NOMINMAX` (#317).
- Failure paths are trimmed at path-component boundaries.
- Hand-written death-tagged benchmarks report body entry instead of terminating.
- Allure results sanitise invalid UTF-8.
- Rerun commands printed for PowerShell quote typographic single quotes.
- Polling with `yield()` under the Linux notification transport no longer overflows the progress queue.
- Completed or cancelled timers are released without waiting for an earlier timer.
- The Linux notifier leaves inherited descriptors untouched when they fail validation.
- A newer producer generation retires the older generation's watchdog subjects.
- A process that exits right after its final notification is not reported as exited early.
- `--help` prints the real version in every build system.
- gentest no longer forces the MSVC runtime into a consumer's cache.
- Installs honour `CMAKE_INSTALL_DATADIR`, find `gentest_codegen` in their own prefix, and do not export the Homebrew libc++ path.
- Bazel `gentest_attach_codegen_textual(main = ...)` links the runtime; Meson passes the fmt fallback include to codegen.
- The clang-tidy gate, `ctest -R` steps, and negative codegen checks fail when they check nothing.
- Mock inspection of two targets in one directory no longer shares precompiled modules, which failed parallel builds intermittently.
- Every codegen step uses the run's own module classification of a source, so macro-selected module declarations (Clang 22 and older) build.
- Mocking a named-module type defined in a header included in the module's purview fails with a clear error instead of generating no mock.

## 1.3.0 - 2026-10-18

### Added

- One-shot benchmarks with `bench_once`, application-supplied primary durations
  with `bench_time("supplied")`, named timing distributions, and owning
  measurement snapshots available during local fixture teardown.
- Measured reports include execution and timing policies, named summaries, and
  P99 statistics. Comparisons identify incompatible timing or sampling policies.
- `--list-selected` previews the execution selection without constructing
  fixtures. `--fail-on-empty` and CTest discovery's `FAIL_ON_EMPTY` option can
  reject empty selections before fixture setup.
- Maintainers can request complete PR validation with `/full-ci`, a bot
  checkbox, or manual dispatch. Requests validate permissions and pin the
  candidate, base, and merge revisions.

### Changed

- Repository compiler and lint tooling consistently select LLVM 23. Older LLVM
  versions remain explicit compatibility lanes in full CI.
- Package integration tests share immutable installed-package fixtures. Full CI
  preserves the supported OS, compiler, build-system, sanitizer, and QEMU lanes.
- Coverage diagnostics are generated after completed tests even when tests fail;
  incomplete coverage still fails the existing coverage gates.

### Fixed

- Machine-readable reports route fixture diagnostics to stderr, preserving
  parseable report output on stdout.
- Fatal analyzer assertion macros support MSVC's traditional preprocessor.
- CMake discovery honors filters whose text resembles a false CMake value.
- With Ninja and Ninja Multi-Config, module registration uses each linked
  provider's compile settings for the selected configuration and tracks its headers.
  Codegen searches target system includes before host fallback directories.
- Host LLVM tools and SDK packages are selected coherently. Imported-library
  configuration mappings, stale Windows DIA dependencies, and inherited scanner
  settings are handled consistently across compatibility toolchains.
- Cross-compiled test helpers preserve target execution and emulator metadata.
- Parallel benchmark and jitter Allure checks use independent report directories;
  report-isolation validation handles single-config and multi-config generators.

## 1.2.2 - 2026-10-04

### Changed

- Every pull request automatically runs Clang Format and Clang Tidy, including
  draft PRs and documentation-only changes. Full CI remains available through
  the Actions button or a command that selects a PR's branch and base commit.
- Windows Clang and MSVC CI validation use `RelWithDebInfo` consistently for
  configure, build, and test steps.

### Fixed

- Artifact-manifest validation uses response files to avoid Windows command-line
  length limits while preserving quoted paths and arguments.
- Response-file argument storage reserves its known capacity, fixing the
  clang-tidy error that caused master CI to fail.
- Updating or publishing a release draft preserves its version tag and target
  commit instead of resetting the tag to an untagged placeholder.

## 1.2.1 - 2026-10-02

### Changed

- Public releases now publish signed source TGZ/ZIP archives for every OS instead
  of Linux-only LLVM-bound host developer kits. Source archives include the
  runtime and codegen sources, checksums, and commit/tool provenance. Portable
  codegen binaries per OS/architecture remain tracked in #136.

### Fixed

- Codegen builds with GCC 16 in C++26 mode using a typed delimiter lookup.
- Release titles match their version tags, and the README CI badge tracks the
  current master workflow.
- Jitter summaries expose sampling mode and calls per sample, label batch
  maxima and histograms, and warn when averaging can hide individual-call
  latency spikes. JSON/CSV and Allure exports carry the sampling metadata.

## 1.2.0 - 2026-09-29

### Added

- Optional Glaze JSON and cbor_tags CBOR recording adapters, pinned vcpkg
  features, and an executable runtime recording example.
- Runtime scalar properties and owned structured records with case, suite, and run
  scopes, versioned record bundles, JUnit properties, and Allure attachments.
- Executable examples for parameterized cases, fixtures, mocks, measured results,
  and metadata exports.
- A private local validation runner and report collector for the exhaustive
  platform suite, with a manually dispatched full GitHub CI profile.

### Changed

- Recording, inventory, and measured reports share one UTF-8-safe JSON string
  encoder.

- Transitional release archives are explicitly named as LLVM-bound host
  developer kits and carry a validated, machine-readable artifact contract.
- Standalone release manifests and SBOMs use artifact-scoped names so future
  source SDK and platform-codegen assets can coexist without collisions.
- Pull-request CI starts only when manually dispatched; master pushes run a
  smaller routine bundle.

### Fixed

- Runs without report exporters release completed synchronous and asynchronous
  case recordings instead of retaining a history for every repetition.
- Recording reports share immutable payload storage across cases and Allure
  writes, avoiding repeated copies of run and suite payloads.
- JUnit preserves whitespace in recorded property keys and values; recording
  verification reads UTF-8 consistently across host locales.

- Draft publication resumes through its numeric GitHub release ID, avoiding
  tag-based draft lookups that return 404 after successful creation.
- Codegen accepts LLVM 23's relocated USR-generation header and component while
  retaining compatibility with LLVM 20–22.
- Codegen preserves compiler delimiters, fallback-header semantics, and
  clang-cl/MSVC driver defaults, restoring strict Windows builds.
- CMake discovery preserves punctuation in case names and rejects death tests
  whose process could not launch.
- Mock dispatch preserves declared rvalue-reference argument types, and measured
  JSON replaces invalid UTF-8 consistently.
- Xmake resolves the Gentest root even when an earlier prefix candidate is
  unavailable (for example, from a shallow checkout under `/tmp`).

## 1.1.0 - 2026-08-26

### Added

- Added opt-in analyzer-aware `ASSERT_TRUE` and `ASSERT_FALSE` fatal guards
  through `gentest/analyzer_assertions.h`.

### Changed

- Generated CMake registration sources are marked `SKIP_LINTING`, keeping
  consumer static-analysis runs focused on authored sources.
- Pull-request CI avoids duplicated package-consumer work and uses a shared
  Python fixture harness for CMake regression tests.

### Fixed

- Release publication can safely resume a matching verified draft while still
  refusing to replace an already-published release.

## 1.0.0 - 2026-08-23

Unstable inside. No backward compatibility.

### Added

- Third-party mock backends.
- CMake-only mock generation.
- CMake module registration support.
- Ordinary importer registration units for exported module cases.
- Generated artifact manifests.
- Artifact manifest validation command.
- Module registration CLI options.
- Additive header-declaration registration for ordinary textual targets.
- Unsupported module input diagnostics.
- Module registration regression coverage.
- Header-only test targets: an annotated header alone can form a test target,
  and the generated registration sources become its translation units.
  Supported by CMake, Bazel, Meson, and Xmake.

### Changed

- Bazel consumes generated registrations.
- Xmake uses explicit module names.
- Meson emits generated-output depfiles.
- Non-CMake artifacts match codegen contracts.
- CMake classifies modules from metadata.
- Installed packages include gentest_codegen.
- AppleClang requires Xcode 26.
- Named-module registration now requires importer-reachable exported cases,
  fixtures, and adapter dependencies. Direct module-owned mock attachments are
  rejected; publish and import an explicit mock-provider target instead.
- Ordinary textual targets retain their authored sources and exact compilation
  database entries. Codegen appends generated registration sources instead of
  replacing authored sources with wrappers.
- Named-module codegen always uses `clang-scan-deps`; the previous
  `OFF`/`ON`/`AUTO` policy and source-scan fallback are removed.
- Codegen no longer hard-fails when `clang-scan-deps` is configured but
  fails and the run contains no named modules. The scanner failure is now
  reported as an info log and only becomes an error when named-module
  dependency resolution is actually required.
- Xmake textual codegen now shortens generated registration stems to a
  24-character budget (16-character prefix plus an 8-character digest);
  raw source basenames could previously exceed it.

### Removed

- Ordinary textual-wrapper source replacement, including
  `GENTEST_INTERNAL_TEXTUAL_WRAPPER_COMPATIBILITY`,
  `--textual-wrapper-output`, and `--artifact-owner-source`.
- `GENTEST_CODEGEN_SCAN_DEPS_MODE`, `--scan-deps-mode`, and the
  `GENTEST_CODEGEN_SCAN_DEPS_MODE` environment override.

### Fixed

- Generated shared-fixture failure handling stays in its templated caller,
  avoiding an unneeded internal function under clang-cl `/W4 /WX`.
- Codegen parses function bodies normally, avoiding false unused-private-field
  diagnostics under warnings-as-errors while preserving genuine body errors.
- Function-pointer assertion and mock diagnostics use explicit boolean
  conversion instead of MSVC's function-to-object pointer extension, preserving
  stream manipulators and custom insertion operators under warnings-as-errors.
- Compile-command delimiter parsing follows the selected Clang driver mode,
  keeping clang-cl flags such as `-J` from consuming the delimiter as an
  option value from another driver's grammar.
- Listed-header codegen preserves header semantics when borrowing a source-mode
  compile command, so `#pragma once` remains effective under clang-cl `-TP`
  without relaxing warnings-as-errors or changing authored-source parsing.
- Additive codegen no longer mistakes a compile command's end-of-options
  delimiter for a lost semantic option, fixing normal CMake/clang-cl commands
  on Windows. Literal `--` option values remain significant, and the ordered
  semantic-context preservation check remains enabled.
- Meson forwards fmt include directories.
- Codegen strips MSVC `.modmap` module-mapping flags value-aware: a flag
  that takes a separate value argument only consumes the next token when it
  cannot be an option, so an orphaned `-ifcOutput` value (dropped when LLVM
  borrows a compile command for a file absent from the database) can no
  longer swallow the following `-reference` flag and fail the scan with
  "no such file or directory".
- Codegen applies the same value-aware consumption to the GNU-style module
  and dependency-scanning flags that build systems spell with a separate
  value argument (`-fmodule-file`, `-fprebuilt-module-path`, `-fmodule-mapper`,
  `-fdeps-format`, `-fdeps-file`, `-fdeps-target`,
  `-fconcepts-diagnostics-depth`). Clang's option table knows none of them in
  that spelling, so LLVM drops their values when it borrows a compile command;
  the orphaned flag no longer swallows the flag that follows it, and the
  module-argument collector no longer splices a following flag into a bogus
  `-fmodule-file=<flag>` and forwards it into later parse commands.
- Codegen hands `clang-scan-deps` the joined spelling of the module-mapping
  flags it preserves. CMake's Ninja dyndep pipeline emits
  `-fmodule-file <name>=<path>` and `-fprebuilt-module-path <dir>` with the
  value as a separate argument, which clang's option table does not accept, so
  forwarding it verbatim failed the entire dependency scan with
  "unknown argument: '-fmodule-file'" before any dependency was discovered. A
  flag left orphaned by compile-command interpolation carries no mapping and is
  now dropped rather than forwarded as a bare unknown argument.
- Codegen guards absolute POSIX paths when a `cl`-style compile command is
  used on a POSIX host: in MSVC driver mode an absolute path is misparsed by
  the cl option parser as an option -- `/Users/...` as `/U`, and `/Include/...`
  as `/I` with no diagnostic at all -- and the command fails with "no input
  files". Codegen now moves the input file to the end of every MSVC-mode
  command behind `--`, and reorders the external-module precompile tail
  (`--precompile -o <pcm> -- <source>`), so the driver always treats the paths
  as positional inputs. Relocating the input rather than inserting a separator
  in place is what covers the parse command, whose input is followed by
  `-fsyntax-only` and `-fmodule-file=` arguments.

### Documentation

- Added artifact manifest design story.
- Added changelog release notes.

### Limitations

- Ordinary textual annotations must be header-reachable; source-only,
  `static`, and anonymous-namespace cases are rejected.
- Private module fragments are unsupported.
- Module partitions are unsupported.
- Meson remains textual only.
- CMake modules need Ninja.
- CMake modules need module-capable compilers.
