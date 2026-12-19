# Running, debugging and replaying tests

## Rerun a failing case

Copy the `Rerun:` command from the failure summary on stderr. It runs that
case once, keeping its full name and kind. To select a specific input
yourself, use its [listed name](test_selection.md#run-one-input).

```bash
./gentest_metadata --run='metadata/bounded_value(-1)'
```

Run these commands from the [metadata example's build directory](test_selection.md).
The printed commands use POSIX shell quoting on Unix and PowerShell on
Windows. If a command is missing, check for duplicate case names. A
[custom main](runner_api.md) also needs to pass the executable path in
`argv[0]`. For a [death test](death_tests.md), the rerun command includes
`--include-death` and can terminate the process.

## Stop in a debugger

Replace the sample input with a failing case and type `run` at the GDB prompt.

```bash
gdb --args ./gentest_metadata \
  --run='metadata/bounded_value(-1)' \
  --break-on-failure
```

On an assertion or expectation failure, the debugger stops while the
assertion is still on the stack. Continue to finish normal failure
reporting. Expected failures also trigger the trap. Use this option with
a debugger attached because an unhandled trap can end the process.

## Control console output

For a noisy suite, show failure details and the summary. Add
`--log-output=all` when you need to see the last message before a hang.

```bash
./gentest_metadata --output=failures-only
./gentest_metadata \
  --output=compact \
  --log-output=all
```

Both concise modes default to `--log-output=failures`. This collects
`gentest::log()` output from the default sink, including messages from
[workers using the test context](logging_and_threads.md), separately for each run of a
case. Failed, blocked and unexpectedly passing cases show their logs on
stderr. Installed log sinks and [reports](reports.md) still receive their
usual data. See [console options](command_line.md#console-output) for
the full controls.

## Shuffle and repeat

To investigate an order-dependent failure, shuffle the tests on each pass.
Use a fixed seed to reproduce the sequence.

```bash
./gentest_metadata \
  --shuffle \
  --seed=123 \
  --repeat=2
```

Each pass gets a distinct seed, though two passes can have the same order.
Copy the printed `Replay iteration:` command for the failing pass. For
example, to replay the second pass above, run the following.

```bash
./gentest_metadata \
  --shuffle \
  --seed=11400714819323198608 \
  --repeat=1
```

Keep the same inventory and selection. Shuffling preserves
[fixture groups](fixtures.md#case-order-with-shared-fixtures). If replaying
one iteration passes, try the original seed and repeat count. Earlier
iterations may have changed a [shared fixture](fixtures.md#repeat-the-checkout-tests).

## CTest workflows

Use [CTest](discover_tests.md) for a fresh process on each attempt.
For example, run each boundary case up to 50 times, stopping that case
at its first failure. Then rerun the failed entries.

```bash
ctest \
  -L fast \
  --parallel 2 \
  --repeat until-fail:50 \
  --output-on-failure
ctest \
  --rerun-failed \
  --output-on-failure
```

Use `-L` for labels or `-R` for names. Both accept regular expressions,
while the runner's [name filters](test_selection.md#previewing-a-selection)
use wildcards.

## Capture a call's output

To assert what application code wrote to stdout or stderr, pass a synchronous
`void` callback to `gentest::capture_output`. For example, check how a range
check prints a value above the upper limit.

```cpp
#include <gentest/output_capture.h>
#include <gentest/test.h>

#include <algorithm>
#include <iostream>

[[gentest::test]]
inline void print_bounded_value() {
    const auto output = gentest::capture_output([] {
        std::cout << std::clamp(11, 0, 10);
    });

    gentest::expect_eq(output.stdout_text, "10");
    gentest::expect_true(output.stderr_text.empty());
}
```

Capture redirects the process's standard streams. Keep them open and join
any writers, including children that inherit the streams, before the callback
returns. Nested captures on one thread collect their own bytes. Starting a
capture concurrently on another thread throws `std::logic_error`. Gentest
restores the streams even if the callback throws and propagates the exception.

On Windows the caller and Gentest must share the same C runtime standard
streams. Capture uses binary mode. Native writers should fetch current
handles with `GetStdHandle` at the point of use.

The default log sink, live async view and enclosing case result keep their
normal destinations. A custom sink writing to stdout or stderr is captured.
