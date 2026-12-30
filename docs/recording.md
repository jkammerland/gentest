# Runtime properties and structured records

To reproduce a failure, save the seed and device as **properties**.
For a capture you need to inspect later, save its bytes as a **record**.
Both describe what happened during execution. Use
[declared metadata](writing_tests.md) for selection before a run.

## Save a capture

```cpp
#include "gentest/test.h"

#include <array>
#include <cstddef>

namespace device {

[[gentest::test]]
inline void capture() {
    gentest::record_property("seed", 42u);
    gentest::record_property("device", "simulator");

    const std::array bytes{std::byte{0x01}, std::byte{0xff}};
    gentest::record_data("capture", bytes, "application/octet-stream", {.schema = "example.capture/v1"});
}

} // namespace device
```

Run the case and open `index.json` in the new `artifacts/run-…/` directory.
Follow the record's `path` relative to that directory to read the two bytes.

```bash
./my_tests \
  --run=device/capture \
  --records=artifacts
```

The C++20 API comes from `gentest/record.h`, included by `gentest/test.h`
and `gentest/runner.h` and available through `import gentest;`.
Use the [recording example](../examples/08_recording/) to share preparation
between tests and measurements.

## Properties and records

`gentest::record_property(key, value)` sets a property. Values can be null,
`bool`, signed and unsigned integers up to 64 bits, finite floating-point values
up to `double`, and strings. A property owns its value. Setting a key again
replaces the value in the selected scope only. NaN, infinity and empty keys fail
the case.

`gentest::record_data(name, bytes, content_type, options)` appends a record.
It copies the bytes immediately, and records keep their call order. Duplicate
names are allowed. The name and the content type must not be empty;
`options.schema` is an optional identifier. The runner doesn't validate the
encoded data or interpret schemas.

An invalid argument reports a normal, non-fatal failure that starts with
`recording:`, and earlier valid data is kept.

## Scopes

Both functions take a `gentest::RecordScope`. For `record_property()` it is the
third argument, and for `record_data()` it is `options.scope`. The default,
`RecordScope::Current`, depends on where the call runs:

| Call location | Destination |
| --- | --- |
| Test body; local fixture allocation, setup and teardown | The current case [occurrence](command_line.md) |
| Suite fixture allocation, setup and teardown | The fixture's declaring suite |
| Global fixture allocation, setup and teardown | The run |

`RecordScope::Case`, `Suite` or `Run` selects another available scope. A case's
suite destination is its own suite; a [shared fixture](fixtures.md) hook's is the
suite that declares the fixture. Shared fixture hooks have no case, so asking
for `Case` there fails the fixture, and the cases that need it end blocked.

Exporters combine the scopes into one set of effective properties per case:
first the run, then the case's suites from outermost to innermost, then the case
itself. A later scope overrides the same key.

## Where you can record

Record from the test or fixture. A call outside a run or from a worker
thread, even one [using the test context](logging_and_threads.md), aborts the process.
Collect worker data separately and publish it on the test thread.

For benchmarks and jitter, record in setup or teardown. Recording during
a timed call fails the measurement. To summarize latency samples, use
[`recordTimingSamples()`](benchmarks.md#record-named-timing-series).

Each repeat gets its own case ID. Async cases retain their destination
across suspension. Data survives skips, failures and cancellation.
Run and suite data include updates from final teardown. Without an
exporter, gentest releases case data when the case finishes.

## Find the saved files

`--records=DIR` writes a fresh `DIR/run-…/` directory for each invocation. Its
`index.json` lists everything recorded:

| Key | Contents |
| --- | --- |
| `schemaVersion` | `1` |
| `run` | The run's data. |
| `suites` | Suite data, as objects with `name` and `data`. |
| `cases` | One object per case occurrence: `id`, `name`, `suite`, `kind` (`test`, `bench` or `jitter`), `file`, `line`, `owner`, `requirements`, `tags`, `outcome` and `data`. |
| `errors` | Infrastructure errors known when the index was written. |

Each `data` object has typed `properties` and a `records` array. A record entry
has `sequence`, `name`, `contentType`, `schema` and `path`, which is relative to
the run directory. `outcome` is one of `pass`, `fail`, `skip`, `blocked`,
`xfail`, `xpass` or `canceled`.

Payload files have generated names; find each file through its `path`. The
extension is `.json` for `application/json`, `.cbor` for `application/cbor` and
`.bin` for anything else. The runner publishes `index.json` last, so a failed
export can leave a directory without an index. Concurrent invocations write
separate directories.

## Include records in reports

```bash
./my_tests \
  --junit=results.xml \
  --allure-dir=allure-results
```

`--junit=FILE` adds each case's effective properties as
`gentest.property.<key>` properties, keeps its declared requirements as
`requirement` properties, and links the index in a `gentest.records` property.
If the run recorded `record_data()` payloads but `--records` isn't given, the
runner writes the directory next to the report, as `FILE.records/run-…/`.
Properties alone need no directory.

`--allure-dir=DIR` adds the effective properties as `gentest.property.<key>`
parameters, each record as an attachment with its content type, and a per-case
JSON index of the scopes that apply (the `runtime record index` attachment). Run
and suite payloads are written once and referenced by every case they apply to.
See [Reports](reports.md) for the rest of the JUnit and Allure output.

Listing options, such as `--list-json`, don't run hooks or create record files.
A failed export makes the runner return failure.

## Serialize objects

Choose an adapter to encode an object directly. Include its header
and link its dependency in your target, even with `import gentest;`.

| Format | Header | Dependency | Requirements |
|---|---|---|---|
| JSON | `gentest/record_glaze.h` | [`glaze::glaze`](https://github.com/stephenberry/glaze/tree/v9.1.0) | C++23 |
| CBOR | `gentest/record_cbor.h` | [`cbor::tags`](https://github.com/jkammerland/cbor_tags/tree/v0.29.0) | C++20 and exceptions for the default encoder |

To save the same snapshot in both formats, use both adapters.

```cpp
#include "gentest/record_cbor.h"  // link cbor::tags (C++20)
#include "gentest/record_glaze.h" // link glaze::glaze (C++23)
#include "gentest/test.h"

#include <string>
#include <vector>

namespace snapshots {

struct Snapshot {
    std::string      device;
    std::vector<int> samples;
};

[[gentest::test]]
inline void record_snapshot() {
    const Snapshot value{"simulator", {1, 2, 3}};
    gentest::record_json("snapshot", value, {.schema = "snapshot/v1"});
    gentest::record_cbor("snapshot", value, {.schema = "snapshot/v1"});
}

} // namespace snapshots
```

Each adapter uses its library's defaults and customizations. Unsupported
types fail to compile. Encoding errors and caught exceptions cause a
nonfatal failure and append nothing. For custom options or other formats,
encode the bytes yourself and call `record_data()`.

The [recording example](../examples/08_recording/) shows how to enable
each adapter separately.
