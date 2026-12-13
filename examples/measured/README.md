# Measure a sum per element

Run [the same sum](cases.hpp) forward and backward, using `int` and `long`
accumulators. Each combination has a correctness test, a benchmark for
average cost and a jitter case for variation.

## Build and check the results

Start at the repository root with [gentest installed](../README.md).
Replace `/opt/gentest` with your install prefix.

```bash
cmake -S examples/measured \
  -B build/examples/measured \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/examples/measured
ctest --test-dir build/examples/measured \
  --output-on-failure
```

Expect [12 passing cases](expected_tests.txt). The correctness tests
cover empty input, one element and all 64 elements. [CTest](CMakeLists.txt)
uses short runs for the benchmark and jitter cases.

## Measure a single combination

Use the executable directly for longer measurements. Quote the full name
so the shell passes the template arguments through.

```bash
runner=build/examples/measured/gentest_measured
"$runner" --list-benches
"$runner" --run='measured/sum_throughput<int,false>'
"$runner" \
  --run='measured/sum_latency<int,false>' \
  --jitter-bins=20
```

One call sums 64 elements. `items_per_call(64)` makes `Median/item` the
time per element. The fixture fills the input before timing starts.
The [compiler barriers](../../docs/benchmarks.md#keep-the-work-from-being-optimized-away)
keep the input loads and result observable.

Check `Calls/sample` before interpreting the histogram. If it exceeds one,
a slow call can disappear in the batch average.

## Save all four combinations

Use the same settings for both kinds of measurement. Run this in the same
shell as the previous commands.

```bash
for kind in bench jitter; do
  "$runner" \
    --kind="$kind" \
    --bench-epochs=20 \
    --bench-warmup=5 \
    --bench-min-total-time-s=0.2 \
    --report-format=json > "$kind.json"
done
"$runner" --list-json > inventory.json
```

Match `benchmark` in each report to `name` in the inventory to recover
the template arguments and [metadata](../metadata/).

When [comparing runs](../../docs/benchmarks.md#compare-reports-between-runs),
keep the compiler flags, CPU, power settings and load consistent. This input
fits in a warm cache. Both directions may compile to the same instructions,
and `long` varies in width across platforms.
