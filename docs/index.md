# gentest documentation

## Start here

1. Install gentest on [Linux](install/linux.md), [macOS](install/macos.md) or [Windows](install/windows.md).
2. [Build your first test](../README.md#quick-start) or [choose a build system](buildsystems/downstream_consumers.md).
3. [Run an example](../examples/README.md).

## Write tests

| I want to… | Guide |
| --- | --- |
| Declare, name and group tests | [Writing tests](writing_tests.md) |
| Check values and exceptions | [Assertions](assertions.md) |
| Try multiple inputs or types | [Parameters and templates](parameters.md) |
| Share setup and cleanup | [Fixtures](fixtures.md) · [Custom allocation](fixtures_allocation.md) |
| Substitute a dependency and verify calls | [Mocks](mock_generation.md) |
| Wait for events and callbacks | [Async tests](async.md) (experimental) |
| Check that a program aborts | [Death tests](death_tests.md) |
| Start and stop child processes | [Process ownership](process.md) |
| Stop a worker that stalls | [Progress watchdogs](notifications.md) |
| Simulate a network on Linux | [Network harness](../experimental/harness/README.md) (experimental) · [Design](../experimental/harness/DESIGN.md) |
| Measure throughput and latency | [Benchmarks and jitter](benchmarks.md) |

## Run tests and read results

- [Select tests](test_selection.md), [run them with CTest](discover_tests.md) or [look up a runner option](command_line.md).
- [Debug and replay a failure](runner_workflows.md). Add [failure context](failure_diagnostics.md), [format values](value_formatting.md) or [log from worker threads](logging_and_threads.md).
- [Record data during a test](recording.md) and [publish reports](reports.md).
- [Export the test list](test_inventory.md) or [trace tests to requirements](traceability_standards.md).

## Integrate with your build

- [CMake](buildsystems/downstream_consumers.md#cmake) · [Meson](buildsystems/meson.md) · [Xmake](buildsystems/xmake.md) · [Bazel](buildsystems/bazel.md)
- [Use C++20 modules](modules.md) or [provide your own test runner](runner_api.md).
- [Cross-compile a project](buildsystems/host_toolchain_sysroots.md) or [troubleshoot a Windows build](windows_troubleshooting.md).

## Reference

- [Release notes](../CHANGELOG.md) · [Deprecations](../DEPRECATIONS.md) · [Packages and signatures](packaging.md)
- [Code generation for build integrations](codegen_artifact_protocols.md) · [Artifact schema](schemas/gentest.artifact_manifest.v1.schema.json) · [Mock schema](schemas/gentest.mock_manifest.v1.schema.json)

## Contributing

- [Build and test gentest](../CONTRIBUTING.md) · [Agent instructions](../AGENTS.md)
- [Request CI](ci_profiles.md) · [Validate locally](local_validation.md) · [Test under QEMU](cross_compile/linux_qemu.md)
- [Investigate coverage](coverage_hygiene.md) · [Measure build time](developer_build_measurements.md)
- Upstream Clang issues tracked by CI include [deferred diagnostic storage](issues/libclang_dependent_diagnostic_leak.md) and [constraint deduction](issues/libclang_deduction_failure_leak.md).
