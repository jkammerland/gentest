# Examples

## Build an example

Install gentest and its code generator ([Linux](../docs/install/linux.md),
[macOS](../docs/install/macos.md), [Windows](../docs/install/windows.md)).
Then, from the repository root, point `CMAKE_PREFIX_PATH` at the install prefix:

```bash
cmake -S examples/hello_header_only \
    -B build/examples/hello_header_only \
    -G Ninja \
    -DCMAKE_PREFIX_PATH=/path/to/gentest/install
cmake --build build/examples/hello_header_only
ctest --test-dir build/examples/hello_header_only \
    --output-on-failure
```

## Hello examples

| Example | What it shows |
| --- | --- |
| [`examples/hello_header_only/`](hello_header_only/) | Test cases defined in a single header. |
| [`examples/hello/`](hello/) | Declarations in a header, definitions in a `.cpp` file. |
| [`examples/hello_modules/`](hello_modules/) | Two tests defined in a single named module. |

To run the module example, install gentest with its public modules enabled.
See the [module requirements](../docs/modules.md#requirements).

## Feature examples

| Task | Example |
| --- | --- |
| Scan declarations separately from test bodies | [Declaration headers](declaration_headers/) |
| Test several inputs or types | [Parameters](parameterized/) |
| Share setup across tests | [Fixtures](fixtures/) |
| Check calls to a payment gateway | [Mocks](mocking/) |
| Measure throughput and latency | [Benchmarks and jitter](measured/) |
| Save structured data with test results | [Recording](recording/) |
| Track requirements and owners | [Metadata](metadata/) |
| Wait for events or callbacks | [Async tests](async/) |
| Run functions of one test in several processes | [Team](team/) |
| Wait for a service or check a child’s exit status | [Process ownership](process_owner/) |
| Test two programs over a lossy UDP link | [UDP relay](udp_relay/) |
| Test programs on a private Linux network | [Network harness](network_harness/) · [UDP ring, built from the source tree](../docs/network_harness.md#run-a-larger-network) |
| Stop a stalled worker | [Native watchdog](../docs/notifications.md#run-the-native-example) · [Linux monitor](notifications/) |
