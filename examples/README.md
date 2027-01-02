# Learn gentest one step at a time

Read the numbered examples in order. Each is a small project of its own.

## Run all examples

From the repository root:

```bash
cmake \
  -S examples \
  -B build/examples \
  -G Ninja
cmake --build build/examples
ctest \
  --test-dir build/examples \
  --output-on-failure
```

This uses an installed gentest that is new enough, or else builds this checkout
with its code generator. For the second case, install the
[LLVM and Clang development packages](../docs/install/linux.md). Configuration
says which of the two it uses, and names each example that it skips and what is
missing.

To test one installation and nothing else, configure a new build directory with
its prefix:

```bash
cmake \
  -S examples \
  -B build/examples-installed \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest \
  -DCMAKE_REQUIRE_FIND_PACKAGE_gentest=ON
```

Examples 15 and 16 also need
[network namespaces and tools](../docs/network_harness.md#run-the-example) when
they run. To leave them out:

```bash
ctest \
  --test-dir build/examples \
  -LE harness \
  --output-on-failure
```

To run the tests of one example, add its directory:

```bash
ctest \
  --test-dir build/examples/12_team \
  --output-on-failure
```

## Build one example

With gentest installed ([Linux](../docs/install/linux.md),
[macOS](../docs/install/macos.md), [Windows](../docs/install/windows.md)), each
directory builds alone. Start your own project from a copy of one.

```bash
cmake \
  -S examples/00_hello \
  -B build/hello \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest
cmake --build build/hello
ctest \
  --test-dir build/hello \
  --output-on-failure
```

## Learning order

| Example | Purpose | New idea |
| --- | --- | --- |
| [00_hello](00_hello/) | Write a first test | An attribute turns a function in a header into a test. |
| [01_hello_source_file](01_hello_source_file/) | Keep test bodies in a `.cpp` file | Annotate the declaration in the header and define it elsewhere. |
| [02_parameterized](02_parameterized/) | Test several inputs or types | One function becomes many named tests. |
| [03_fixtures](03_fixtures/) | Share setup across tests | A function parameter requests a fixture, either fresh or shared. |
| [04_metadata](04_metadata/) | Track requirements and owners | Attributes appear in the test list and in reports. |
| [05_mocking](05_mocking/) | Check calls to a payment gateway | A second CMake target generates the mock. |
| [06_async](06_async/) | Wait for events or callbacks | A test can be a coroutine. |
| [07_measured](07_measured/) | Measure throughput and latency | Benchmarks and jitter cases sit next to the tests. |
| [08_recording](08_recording/) | Save data with test results | Fixtures and tests write properties and payloads. |
| [09_declaration_headers](09_declaration_headers/) | Rebuild large suites faster | Code generation scans the declarations, not the bodies. |
| [10_hello_modules](10_hello_modules/) | Write tests in a C++ module | `import gentest;`, with gentest [built with modules](../docs/modules.md#requirements). |
| [11_process_owner](11_process_owner/) | Run a program from a test | `gentest::Process` starts, watches and stops it. [Guide](../docs/process.md) |
| [12_team](12_team/) | Run one test in several processes | Processes wait for each other and may crash. [Guide](../docs/team.md) |
| [13_notifications](13_notifications/) | Stop a stalled worker | A watchdog acts when reported progress stops. |
| [14_udp_relay](14_udp_relay/) | Test retries, failover and fan-out on loopback | Drop a UDP packet, block replies or isolate one of three subscribers. [Guide](../docs/udp_relay.md) |
| [15_network_harness](15_network_harness/) | Test programs on a private Linux network | Each program gets its own network stack. [Guide](../docs/network_harness.md) |
| [16_udp_ring](16_udp_ring/) | Test up to 16 peers | A topology built in a loop, with Boost.Asio programs. [Guide](../docs/network_harness.md#run-a-larger-network) |

## Other build systems

These projects build the same small shop: one suite without a mock, and one with
a generated mock.

| Example | Run the tests |
| --- | --- |
| [Meson](meson/) | `meson test -C build` |
| [Xmake](xmake/) | `xmake test -P .` |
| [Bazel](bazel/) | `bazel test //...` |
