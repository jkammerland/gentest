# Benchmarks and jitter

To estimate average cost, [write a benchmark](#write-a-benchmark).
To see how much latency varies, [measure jitter](#jitter-sampling).
Both run in your test executable. To try them without writing code,
[build the sum example](../examples/07_measured/).

## Write a benchmark

Put a synchronous function in a [test header](writing_tests.md). Here one
call concatenates two strings. The [fixture](fixtures.md) prepares the inputs
once and checks the result after the last call, outside the timed loop.

```cpp
#pragma once

#include "gentest/bench_util.h"
#include "gentest/runner.h"

#include <string>

namespace strings {

struct ConcatInputs : gentest::FixtureSetup, gentest::FixtureTearDown {
    std::string left, right, result;

    void setUp() override {
        left  = "hello";
        right = " world";
    }

    void tearDown() override { gentest::asserts::EXPECT_EQ(result, "hello world"); }
};

[[gentest::bench("concat")]]
inline void concat(ConcatInputs &inputs) {
    inputs.result = inputs.left + inputs.right;
    gentest::doNotOptimizeAway(inputs.result.data());
    gentest::clobberMemory();
}

[[gentest::jitter("concat_latency")]]
inline void latency(ConcatInputs &inputs) {
    concat(inputs);
}

} // namespace strings
```

Give each `bench` and `jitter` attribute a name. Each combination of
[parameters and template arguments](parameters.md) gets its own measurement.
Keep the [compiler barriers](#keep-the-work-from-being-optimized-away)
inside the function so the optimizer preserves the work.

Build with optimization enabled, for example `-DCMAKE_BUILD_TYPE=Release`.
List the cases, then select measurements by kind or by name.

```bash
./my_tests --list-benches
./my_tests --kind=bench
./my_tests --kind=jitter
./my_tests --run=strings/concat
./my_tests --run=strings/concat_latency
```

An unfiltered run executes tests first, then benchmarks, then jitter cases.
Benchmarks and jitter tests each run once in name order within their group. Use `--kind=test` to skip
measurements. [Repeat and shuffle](runner_workflows.md#shuffle-and-repeat) apply only to tests.

## Read the results

Start with `Median/item`. For `strings/concat` it estimates the typical
time for one concatenation. A benchmark times many calls together in a loop
called an **epoch**. Each sample is one epoch's average time per call.
A slow call can barely move that average. For spikes, check the
[jitter histogram](#jitter-sampling).

| Column | Meaning |
|---|---|
| `Samples` | Measured epochs. A `bench_once` case has one. |
| `Iters/epoch` | Calls per epoch, chosen by calibration. |
| `Items/call` | The case's [`items_per_call`](#count-items-per-call), 1 by default. |
| `Median/item`, `Mean/item`, `P05/item`, `P95/item`, `Worst/item` | Statistics of the epoch samples, divided by `Items/call`. |
| `Total` | Time spent in calls, including calibration and warmup. Setup and teardown aren't included. |
| `Baseline Δ%` | Difference of `Median/item` from the suite's [baseline](#compare-cases-with-a-baseline) case, or `-`. |
| `Execution`, `Time source`, `Sampling` | The [execution mode](#choose-how-a-benchmark-executes), clock source and sample type. |

The `Bench debug` table shows total calls and items, the time spent measuring,
in warmup and in calibration, the settings used, and the throughput
(`Calls/sec`, `Items/sec`). A `Benchmark measurements` table follows when a case
published [named timing series](#record-named-timing-series). Jitter cases get
`Jitter summary` and `Jitter debug` tables and a histogram per case (see
[Jitter sampling](#jitter-sampling)).

Each time cell picks its own unit (`ns`, `us`, `ms` or `s`). `--time-unit=ns`
prints every time in nanoseconds and moves the unit into the header, as in
`Median (ns/item)`. `--report-format=markdown` prints the same tables as
Markdown. For tools, save the results [as JSON or CSV](#save-reports-as-json-or-csv).

## Jitter sampling

Read `Sampling` before interpreting the maximum or percentiles for
`strings/concat_latency`.

| Sampling | One sample represents | Maximum column |
|---|---|---|
| `per-call` | One call | `Max` |
| `batch-average` | The mean of `Calls/sample` calls timed together | `Max batch avg` |

When a call takes less than ten times the cost of two clock reads, gentest
times batches with up to 64 samples per epoch. A warning flags averages
that can hide individual spikes. A batch of one still measures a single
call. A mixed table labels the maximum `Max sample`.

`Jitter debug` shows `Mode`, the timing loop that ran (`batch` or `per-call`),
and the estimated timing overhead per call (`Overhead/call`, and `Overhead %` of
the median). For `per-call` that is the cost of one clock read, because a sample
starts inside the first read and ends inside the second. The overhead is
reported, not subtracted.

Each jitter case also gets a histogram with `--jitter-bins=N` equal-width bins
(default 10, at most 10000) from the smallest to the largest sample, per item.
Each row shows the count, percentage and cumulative percentage. If two bins
would print the same range at the displayed precision, the table merges them and
prints a note on stderr.

JSON, CSV and Allure output describe the sampling with these fields:

| Field | Meaning |
|---|---|
| `mode` | `batch` or `per-call`: the timing loop that ran. |
| `sample_kind` | `batch-average` when each sample averages several calls, otherwise `per-call`. A batch of one call has `mode` `batch` and `sample_kind` `per-call`. |
| `calls_per_sample` | The batch size. |
| `sampling_warning` | The warning text, or `null` when samples don't average several calls. Allure metrics leave the field out in that case. In JSON and CSV the warning appears only here. |

## How measurement works

One set of local fixtures serves all calls, including calibration and
warmup. Suite and global fixtures keep their usual [lifetimes](fixtures.md).
The runner uses `std::chrono::steady_clock` and includes the cost of the
wrapper, loop and clock reads.

1. **Calibrate.** Start with one call and double the calls per epoch until
   an epoch takes at least `--bench-min-epoch-time-s`. A second epoch checks
   the count: if it takes less than half that time, for example because the first
   call built a cache, doubling continues.
2. **Warm up.** Run `--bench-warmup` epochs and discard their samples. The check
   epoch is the first of them. With no warmup it counts as calibration.
3. **Measure.** Collect `--bench-epochs` epochs and meet the minimum total
   time. Once the minimum is met, the maximum time can stop a slow case
   before it reaches the requested epoch count.

Request 20 epochs and at least 0.2 seconds of measurement per case.

```bash
./my_tests \
  --kind=bench \
  --bench-epochs=20 \
  --bench-warmup=5 \
  --bench-min-total-time-s=0.2
```

The same settings control jitter. See [measurement options](command_line.md#measured-runs)
for defaults and limits.

### Keep CTest runs short

[CTest discovery](discover_tests.md) registers each benchmark and jitter test separately.
Pass shorter settings to CTest and use the executable directly for longer
measurements. Ordinary tests ignore these options.

```cmake
gentest_discover_tests(my_tests EXTRA_ARGS
    --bench-epochs=3
    --bench-warmup=1
    --bench-min-epoch-time-s=0.0001
    --bench-min-total-time-s=0
    --bench-max-total-time-s=0.02)
```

## Keep the work from being optimized away

An optimizing compiler removes work whose result is never used, and the
benchmark then times nothing. `gentest/bench_util.h` has two compiler barriers:

- `gentest::doNotOptimizeAway(value)` makes the compiler assume that `value` is
  used, so the code that computes it must run. It keeps the whole object you
  pass, but not memory that the object points to. To keep separately owned
  storage, such as the characters of a `std::string`, pass a pointer to it
  (`result.data()`) and call `clobberMemory()` after it.
- `gentest::clobberMemory()` makes the compiler assume that any memory may be
  read or written at that point, so it can't drop earlier stores or reuse values
  it loaded before.

Neither stops the compiler from folding a computation on inputs it can see at
compile time, so read inputs at run time, for example from a fixture or a
`volatile`. They constrain the compiler, not the CPU, and don't synchronize
threads.

With MSVC (but not clang-cl), `doNotOptimizeAway()` calls an opaque function in
the gentest runtime instead of using inline assembly; that call and the store of
the value count toward the measured time.

With named modules, `import gentest.bench_util;` provides both functions;
`import gentest;` doesn't (see [Named modules](modules.md)).

## Count items per call

By default the time columns are per call. When one call does several units of
work, declare how many with `items_per_call(N)` (alias `ops_per_call(N)`). The
time columns are then divided by `N`, and `Items/call` shows `N`. This example
belongs inside `namespace strings` after the first benchmark.

```cpp
// Four concatenations per call: the time columns are divided by four.
[[using gentest: bench("concat_x4"), items_per_call(4)]]
inline void concat_x4(ConcatInputs &inputs) {
    for (int i = 0; i < 4; ++i) {
        inputs.result = inputs.left + inputs.right;
        gentest::doNotOptimizeAway(inputs.result.data());
        gentest::clobberMemory();
    }
}
```

- Count completed work, not inputs: concatenating three strings into one result
  is one item.
- Write `N` as a plain positive decimal integer, without a prefix, suffix, digit
  separator or leading zero: `items_per_call(1024)` is valid;
  `items_per_call(0x400)` and `items_per_call(1'024)` are errors.
- `Iters/epoch` and `Calls/sample` count calls, not items.
  [Named timing series](#record-named-timing-series) are never divided by `N`.

## Compare cases with a baseline

To compare `concat_x4` with `concat` in the same run, change the
attribute on `concat` in the first example as shown below.

```cpp
[[using gentest: bench("concat"), baseline]]
inline void concat(ConcatInputs &inputs) {
    inputs.result = inputs.left + inputs.right;
    gentest::doNotOptimizeAway(inputs.result.data());
    gentest::clobberMemory();
}
```

Run both benchmarks together with `./my_tests --kind=bench`.

`Baseline Δ%` is the difference between a case's `Median/item` and the
baseline's, as a percentage of the baseline; the baseline itself shows `+0.00%`.
Jitter summaries add `Baseline SD Δ%` for the standard deviation per item. In
JSON and CSV the values are `baseline_delta_pct` and
`baseline_stddev_delta_pct`.

- A case is compared only with a baseline measured the same way (see
  [Measurements that are not comparable](#measurements-that-are-not-comparable));
  otherwise its delta is `-` in tables and `null` in JSON and CSV.
- The baseline must run in the same invocation; if your selection leaves it out,
  there are no deltas.
- If two baseline cases of a suite were measured the same way, the first one in
  run order is used.

## Choose how a benchmark executes

Use a per-benchmark attribute when repeating the operation would change
what you measure. For example, measuring startup after warmup would miss
the cost of the first call.

| Goal | Declaration |
|---|---|
| Skip warmup but still calibrate | `[[using gentest: bench("encode"), bench_warmup(0)]]` |
| Run once without calibration or warmup | `[[using gentest: bench("startup"), bench_once]]` |
| Use a device timer | `[[using gentest: bench("transfer"), bench_once, bench_time("supplied")]]` |

These settings apply only to benchmarks and override command-line settings.
Supplied timing requires `bench_once`.
Use a nonnegative decimal integer for `bench_warmup`. A positive warmup
count conflicts with `bench_once`. The default clock is `bench_time("runner")`.

## Supply your own timing

A transfer can finish on the device long after the function that
submitted it returns. Wait for completion, then report the duration from
your device timer. Supply `run_transfer_to_completion()` in your application.

```cpp
#pragma once

#include "gentest/benchmark.h"
#include "gentest/runner.h"

#include <chrono>
#include <cstdint>

namespace transfers {

// Stand-ins for your application's code.
struct TransferResult {
    std::chrono::nanoseconds elapsed{}; // submit to completion, timed by your code
    std::uint64_t            completed_items = 0;
};
TransferResult run_transfer_to_completion();

[[using gentest: bench("transfer"), bench_once, bench_time("supplied")]]
inline void transfer() {
    const auto result = run_transfer_to_completion();
    gentest::setBenchmarkDuration(result.elapsed, result.completed_items);
}

} // namespace transfers
```

- Call `setBenchmarkDuration()` exactly once, on the test's own thread, in the
  timed call or in a local fixture's `tearDown()`. Supply a positive, finite
  duration that fits the timer range and a positive item count.
- gentest doesn't wait for your asynchronous work and takes the interval as you
  pass it, so for an end-to-end time include completion, not just submission.
- `setBenchmarkDuration(elapsed)` uses the case's `items_per_call` (1 by
  default). `setBenchmarkDuration(elapsed, items)` replaces that count instead
  of multiplying it: `setBenchmarkDuration(2s, 1000)` reports 2 ms per item,
  even with `items_per_call(16)`.
- The report keeps the runner's own time of the call (`Total`,
  `measured_call_wall_time_s`) next to the supplied time.
- A supplied time doesn't hide a failure: assertions, exceptions and a failing
  teardown fail the case anyway.

## Record named timing series

To separate packet latency from GPU compute time, collect observations
during a pipeline run. Publish each series in a local fixture's teardown.
The report summarizes each one alongside the primary measurement.

```cpp
#pragma once

#include "gentest/benchmark.h"
#include "gentest/runner.h"

#include <chrono>
#include <cstdint>
#include <ranges>
#include <vector>

namespace pipeline {

struct Frame {
    std::chrono::microseconds transfer_duration{};
};

struct PipelineRun;
void run_pipeline(PipelineRun &run);                                          // your code
void save_for_application_report(const gentest::MeasurementSnapshot &snapshot); // your code

struct PipelineRun : gentest::FixtureTearDown {
    // Filled by your code during the call.
    std::vector<std::chrono::nanoseconds> packet_latencies;
    std::vector<std::uint64_t>            gpu_elapsed_ns; // raw device counters
    std::vector<Frame>                    frames;

    void tearDown() override {
        // A range of std::chrono durations carries its unit.
        gentest::recordTimingSamples("packet_latency", packet_latencies);

        // Plain numbers need the unit of one count.
        gentest::recordTimingSamples("gpu_compute", gpu_elapsed_ns, std::chrono::nanoseconds{1});

        // Any input range works, including lazy views.
        auto transfers = frames | std::views::transform([](const Frame &frame) { return frame.transfer_duration; });
        gentest::recordTimingSamples("transfer", transfers);

        // An owning copy of the primary result and the series published so far.
        if (const auto snapshot = gentest::currentMeasurement()) {
            save_for_application_report(*snapshot);
        }
    }
};

[[using gentest: bench("pipeline"), bench_once]]
inline void pipeline(PipelineRun &run) { run_pipeline(run); }

} // namespace pipeline
```

- Collect worker observations and publish them with `recordTimingSamples()`
  in a local fixture's `tearDown()` on the test thread. Calling this function,
  `setBenchmarkDuration()` or `currentMeasurement()` on a worker thread aborts
  the process, even on a [worker with a test context](logging_and_threads.md).
- Publish each non-empty name once per case.
- A range of `std::chrono::duration` values carries its unit. A range of plain
  numbers (integers or floating point, not `bool`) needs a positive, finite unit
  as the third argument.
- gentest reads the range once, right away, so single-pass ranges and lazy
  views work.
- Samples may be zero. A negative, non-finite or too large sample, or an
  exception while reading the range, fails the case and publishes nothing of
  that series; earlier series remain.
- An empty range publishes an unavailable series: count 0, shown as `-` in
  tables and `null` in JSON and CSV.

Each summary has the count, minimum, maximum, mean, median, population standard
deviation, P05, P95 and P99, in nanoseconds. Percentiles interpolate linearly
between the sorted samples: for samples of 1, 2, 3, 4 and 5 ns, P99 is 4.96 ns.
Series are independent of each other and of the primary timing: they aren't
divided by `items_per_call`, may overlap, and needn't add up to the primary
time.

gentest keeps only the summary. To export raw samples, device metadata or a
trace, record them in teardown with the [recording API](recording.md).

### Read the measurement in teardown

`gentest::currentMeasurement()`, used at the end of the example above, returns
what has been measured so far as a `gentest::MeasurementSnapshot`. It is an
owning copy that you can keep or serialize:

- `primary`: the case's own timing. Its `kind`, `execution`, `time_source` and
  `sampling` say how the case was measured. Its `statistics` hold a sample count
  and, when available, a `DurationSummary` (`min_ns`, `max_ns`, `mean_ns`,
  `median_ns`, `stddev_ns`, `p05_ns`, `p95_ns`, `p99_ns`). It also has the call
  and item counts and the seconds spent measuring, in warmup and in calibration.
  The summary tables don't show the primary P99; read it here.
- `timings`: the named series published so far, in order.

Call it only in the teardown of a measured case; elsewhere it fails the case.
It returns `std::nullopt` while there is no primary result, for example in a
supplied-time case before `setBenchmarkDuration()`. The snapshot is
provisional: it has neither the final outcome nor the time of the teardown.

Primary statistics are in nanoseconds per call, not per item:
`setBenchmarkDuration(2s, 1000)` gives a snapshot `median_ns` of `2e9` and a
report `median_ns_per_item` of `2e6`.

## Save reports as JSON or CSV

Select only benchmarks or jitter cases. Redirect the report to a file
for [comparison](#compare-reports-between-runs) or further processing.

```bash
./my_tests \
    --kind=bench \
    --report-format=json > bench.json

./my_tests \
    --kind=jitter \
    --report-format=csv > jitter.csv
```

The JSON document has three members:

- `report`: `bench`, `jitter`, or `measured` when the run has both kinds.
- `tables`: one object per table, with `report`, `id`, `title` and `rows`. Each
  row is an object of fields.
- `issues`: one object per failure of a measured case, one per case that was
  skipped, blocked, failed as expected or passed unexpectedly, plus runner-level
  failures, with `name`, `file`, `line`, `message` and `infrastructure`. The
  `message` starts with `SKIP`, `BLOCKED:`, `XFAIL` or `XPASS` for those four
  outcomes. None of these cases have table rows.

CSV has one line per field under the header `report,table,row,field,type,value`.
`type` is `string`, `number`, `bool` or `null`, and the issues appear in a table
named `issues`. The output starts like this:

```text
report,table,row,field,type,value
bench,bench.summary,0,benchmark,string,strings/concat
bench,bench.summary,0,suite,string,strings
bench,bench.summary,0,is_baseline,bool,false
bench,bench.summary,0,execution_mode,string,calibrated
```

### Fields

<details>
<summary>Field names by table</summary>

| Table `id` | One row per | Fields |
|---|---|---|
| `bench.summary` | benchmark | `benchmark`, `suite`, `is_baseline`, `execution_mode`, `time_source`, `sampling_kind`, `samples`, `iters_per_epoch`, `items_per_call`, `median_ns_per_item`, `mean_ns_per_item`, `p05_ns_per_item`, `p95_ns_per_item`, `worst_ns_per_item`, `wall_time_s`, `measured_call_wall_time_s`, `baseline_delta_pct` |
| `bench.debug` | benchmark | `benchmark`, `suite`, `epochs`, `iters_per_epoch`, `items_per_call`, `total_calls`, `total_items`, `measured_time_s`, `measured_call_wall_time_s`, `wall_time_s`, `warmup_time_s`, `calibration_iters`, `calibration_time_s`, `min_epoch_time_s`, `min_total_time_s`, `max_total_time_s`, `calls_per_sec`, `items_per_sec` |
| `jitter.summary` | jitter case | `benchmark`, `suite`, `is_baseline`, `execution_mode`, `time_source`, `sampling_kind`, `mode`, `sample_kind`, `calls_per_sample`, `sampling_warning`, `samples`, `items_per_call`, `median_ns_per_item`, `mean_ns_per_item`, `stddev_ns_per_item`, `p05_ns_per_item`, `p95_ns_per_item`, `min_ns_per_item`, `max_ns_per_item`, `wall_time_s`, `measured_call_wall_time_s`, `baseline_delta_pct`, `baseline_stddev_delta_pct` |
| `jitter.debug` | jitter case | `benchmark`, `suite`, `mode`, `batch_mode`, `sample_kind`, `calls_per_sample`, `samples`, `iters_per_epoch`, `items_per_call`, `overhead_mean_ns_per_call`, `overhead_sd_ns_per_call`, `overhead_ratio_pct`, `measured_time_s`, `measured_call_wall_time_s`, `warmup_time_s`, `min_total_time_s`, `max_total_time_s`, `wall_time_s` |
| `jitter.histogram` | histogram bin | `benchmark`, `suite`, `mode`, `sample_kind`, `calls_per_sample`, `bin`, `range_lo_ns_per_item`, `range_hi_ns_per_item`, `inclusive_hi`, `count`, `percent`, `cumulative_percent` |
| `bench.measurements`, `jitter.measurements` | named series | `benchmark`, `suite`, `series`, `count`, `execution_mode`, `time_source`, `sampling_kind`, `min_ns`, `max_ns`, `mean_ns`, `median_ns`, `stddev_ns`, `p05_ns`, `p95_ns`, `p99_ns` |

</details>

- `execution_mode` is `calibrated` or `once`, and `time_source` is `runner` or
  `supplied`.
- `sampling_kind` is `epoch-average` for a calibrated benchmark, `single-call`
  for `bench_once`, `per-call` or `batch-average` for a jitter case, and
  `observation` for a named series.
- `wall_time_s` covers all calls, including calibration and warmup.
  `measured_call_wall_time_s` is the runner's time for the measured calls only.
- Values that don't exist are `null`, such as `baseline_delta_pct` without a
  baseline.

### Keep stdout for the report

For a run containing only benchmarks or jitter tests, gentest writes JSON and
CSV reports to `std::cout`. If a test replaces its stream buffer, restore it
before returning so the report reaches stdout.

- Skip and blocked lines, failure messages, `Rerun:` lines, notes, GitHub
  annotations and the run summary (printed only when something failed) go to
  stderr.
- The default `gentest::log()` sink writes to stderr. Add
  `--log-output=failures` to print captured logs only for failed cases (see
  [Logging and threads](logging_and_threads.md)).
- Log sinks that your program installs, and anything your code prints itself,
  are not redirected, so keep them off stdout.

## Compare reports between runs

Save `baseline.json` before a change and `current.json` after it.
From a gentest checkout, use the [Python 3 comparison script](../scripts/compare_measured_reports.py)
to fail when a metric increases by more than 10%.

```bash
python3 scripts/compare_measured_reports.py \
  --baseline baseline.json \
  --current current.json \
  --fail-regression-pct 10 \
  --markdown-out measured-compare.md
```

Rows match by kind, case name and series name. By default the script
compares median, P95 and standard deviation where available, per item for
case summaries and per observation for named series. Unavailable statistics
appear separately.

| To change the comparison | Option |
|---|---|
| Compare selected fields only | Repeat `--metric <field>`. The field must be available in both reports for each pair. |
| Ignore small absolute changes | Set `--min-regression-delta`. A regression must exceed both thresholds. |
| Fail on added or removed cases | Use `--fail-on-new` or `--fail-on-missing`. |
| Print Markdown to stdout | Omit `--markdown-out`. |

| Exit code | Meaning |
|---|---|
| `0` | No regression over the threshold. |
| `1` | A regression over the threshold, or a case that `--fail-on-new` or `--fail-on-missing` rejects. |
| `2` | Invalid input, such as an unreadable or malformed report, duplicate rows, or a requested metric missing from one report. Also returned when no metric can be compared. Read stderr for input errors. |

### Measurements that are not comparable

Two rows are comparable only when they were measured the same way: the same
`execution_mode`, `time_source` and `sampling_kind`, and, when either side uses
`batch-average` sampling, the same `calls_per_sample`. The script lists other
rows under `Not Comparable` with the field that differs. Jitter calibration can
choose a different batch size in two runs of the same binary, so this can happen
without any code change. When no metric value can be compared at all, the
script writes the summary and exits with `2`.

[Baseline deltas](#compare-cases-with-a-baseline) within one report follow the
same rule.

## Measured cases in JUnit and Allure

In JUnit and Allure reports, each measured case is one test case. For a passing
case, the reported time covers its calls, including calibration and warmup. In
Allure, a passing measured case also carries metrics, plots, the jitter
histogram and samples, and its named series as attachments; [Reports](reports.md)
lists them.

## When a measurement fails

A failed check stops measurement of that case. The first failure identifies the
case and phase, for example `benchmark setup failed for strings/concat`; other
failures follow it. In a timed call, the first failed check also ends the call,
even an `EXPECT_*`. Teardown still runs after a failed setup or call. The
executable exits with `1` and runs the remaining cases unless you pass
`--fail-fast`.

[`gentest::xfail()`](assertions.md) in setup, a timed call or teardown applies to
the whole case, as in a test. A case that fails as expected or passes
unexpectedly has no results in the tables.

To [record properties](recording.md), use fixture setup or teardown. Recording
during a timed call fails the case.
