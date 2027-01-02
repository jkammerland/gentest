# gentest documentation

## Start here

1. Install gentest on [Linux](install/linux.md), [macOS](install/macos.md) or [Windows](install/windows.md).
2. [Build your first test](../README.md#quick-start) or [choose a build system](buildsystems/downstream_consumers.md).
3. [Learn from the numbered examples](../examples/README.md).

## Write tests

- [Writing tests](writing_tests.md) — attributes, names, tags and out-of-line definitions.
- [Assertions](assertions.md) — `EXPECT_*`, `ASSERT_*`, exceptions, skip and xfail.
- [Failure diagnostics](failure_diagnostics.md) — scoped context, matchers and libassert expressions.
- [Formatting values](value_formatting.md) — custom output with `gentest::format_value`.
- [Parameters and templates](parameters.md) — input rows, numeric ranges and template matrices.
- [Fixtures](fixtures.md) — local, suite and global lifetimes, setup and teardown.
- [Fixture allocation hooks](fixtures_allocation.md) — custom construction and ownership with `gentest_allocate`.
- [Async tests](async.md) — C++20 coroutines, events, cancellation and event loops.
- [Tests with several processes](team.md) — events, channels, barriers and crashes across processes.
- [Child processes](process.md) — starting and stopping workers.
- [UDP relay and network](udp_relay.md) — packet loss, delay, reordering and partitions on loopback.
- [Linux network harness](network_harness.md) — network isolation, NAT and traffic shaping. See the [harness design](network_harness_design.md).
- [Death tests](death_tests.md) — expected crashes, exit status and diagnostics.
- [Mocks](mock_generation.md) — generation, expectations, matchers, gMock and Trompeloeil.
- [Logging and threads](logging_and_threads.md) — log sinks, worker threads and live output.
- [Benchmarks and jitter](benchmarks.md) — timing, JSON and CSV reports, and comparisons.
- [Runtime properties and structured records](recording.md) — recording and exporting test data.
- [Named modules](modules.md) — `import gentest;`, registration, mocks and toolchain requirements.

## Run tests and read results

- [Command-line options](command_line.md) — runner flags, exit codes and environment variables.
- [Test selection](test_selection.md) — names, tags, filters and previews.
- [Running, debugging and replaying tests](runner_workflows.md) — debugger breaks, captured output and shuffle replay.
- [CTest integration](discover_tests.md) — discovery, labels and death tests.
- [Reports](reports.md) — JUnit, Allure, GitHub annotations and CDash.
- [Test inventory](test_inventory.md) — JSON case lists for IDEs and CI.
- [Requirements traceability](traceability_standards.md) — trace matrices from `req(...)`.
- [Notifications and progress watchdogs](notifications.md) — progress, timeouts and framework events.

## Integrate with your build

- [Choosing a build system](buildsystems/downstream_consumers.md) — CMake, Meson, Xmake and Bazel support.
- [Meson](buildsystems/meson.md) — wraps and subprojects.
- [Xmake](buildsystems/xmake.md) — installed packages and helper functions.
- [Bazel](buildsystems/bazel.md) — Bzlmod and the code generation toolchain.
- [Host toolchains and cross-compiling](buildsystems/host_toolchain_sysroots.md) — host Clang and target sysroots.
- [Embedding the runner](runner_api.md) — custom `main()` and hand-written cases.
- [Windows troubleshooting](windows_troubleshooting.md) — LLVM discovery, headers and build errors.

## Reference

- [Release notes](../CHANGELOG.md) · [Deprecations](../DEPRECATIONS.md) · [Packages and signatures](packaging.md)
- [Code generation for build integrations](codegen_artifact_protocols.md) · [Artifact schema](schemas/gentest.artifact_manifest.v1.schema.json) · [Mock schema](schemas/gentest.mock_manifest.v1.schema.json)

## Contributing

- [Build and test gentest](../CONTRIBUTING.md) · [Agent instructions](../AGENTS.md)
- [Request CI](ci_profiles.md) · [Validate locally](local_validation.md) · [Test under QEMU](cross_compile/linux_qemu.md)
- [Investigate coverage](coverage_hygiene.md) · [Measure build time](developer_build_measurements.md)
- Upstream Clang issues tracked by CI include [deferred diagnostic storage](issues/libclang_dependent_diagnostic_leak.md) and [constraint deduction](issues/libclang_deduction_failure_leak.md).
