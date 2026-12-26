# Logging and threads

This page shows how a test hands work to its own threads, how to log from
them with `gentest::log()`, and where log messages go. It also covers the live
view that a run with async cases shows in a terminal.

## Log from a worker thread

Every running case has a test context. A thread you start has none, so give it
the case's context before it calls gentest:

```cpp
#include "gentest/test.h"

#include <future>
#include <thread>

using namespace gentest::asserts;

[[gentest::test]]
inline void worker_log() {
    auto context = gentest::current_context();

    std::promise<int> result;
    auto              answer = result.get_future();
    std::thread       worker([context, &result] {
        auto guard = gentest::use_context(context);
        gentest::log("worker started");
        result.set_value(6 * 7);
    });
    worker.join();

    EXPECT_EQ(answer.get(), 42);
}
```

Keep the guard alive while the worker logs. When the guard goes out of scope,
the thread gets its previous context back. Send results back to the test for
assertions.

## What a worker can do

With the test's context, a worker can:

- call `gentest::log()`;
- check `context.stop_requested()` or wait on `context.stop_token()`;
- publish progress through `gentest::currentNotifier()` (see
  [Notifications](notifications.md));
- call mocked methods, as long as the calls satisfy the test's expectations.

Everything that decides or describes the outcome belongs to the test's own
thread or coroutine:

- assertions and expectations (`EXPECT_*`, `ASSERT_*`, `gentest::expect*`,
  `gentest::require*`), even ones that pass;
- `gentest::fail()`, `gentest::skip()` and `gentest::xfail()`;
- `gentest::diagnostic_context(...)` scopes;
- mock configuration (`EXPECT_CALL`, `make_nice`, changing an expectation), and
  mock calls that fail, such as an unexpected call;
- `gentest::record_property()` and `gentest::record_data()`;
- `gentest::recordTimingSamples()`, `gentest::setBenchmarkDuration()` and
  `gentest::currentMeasurement()`.

Any of these in a worker context aborts the process with a message that names
the call, for example:

```text
gentest: fatal: assertion/expectation called from a worker context.
        Send the result back to the test and check it there.
```

A worker without a context, or one that calls `use_context()` after the
case has ended, can't log, check or record. Even `gentest::log()` aborts there:

```text
gentest: fatal: log called without an active test context.
        Did you forget to set the current context in this thread/coroutine?
```

On a thread without a context, calls that report nothing work:
`current_context()` returns an empty context, `currentNotifier()` returns a
disabled handle, and a mock call that matches its expectations runs normally. A
failing mock call aborts with
`gentest: fatal: assertion/expectation recorded without an active test context.`
(see [Mocks](mock_generation.md)).

## When the case ends

When the case body and its local fixtures have finished, gentest requests stop
on the case's context. It then waits until every guard for that context has been
destroyed, and only then reports the case. Shared fixture setup and teardown end
the same way.

Work that can outlive the case body, such as a thread owned by a suite fixture,
can watch `context.stop_requested()` or `context.stop_token()` and finish
early. The runner also requests stop when it cancels an async case, for example
after a failure under `--fail-fast`. During cancellation gentest requests stop
and waits for guards to drain before destroying the suspended case body and
running local fixture teardown.

Stop and join workers that the body owns or that borrow its data before those
objects go out of scope. Ensure these workers can finish independently of local
fixture teardown. A worker holding a guard must release it without waiting for
the body's destructor. On normal completion, a worker joined inside the body
must also be able to finish before gentest requests stop.

> [!WARNING]
> If a worker never destroys its guard, for example a detached or stuck thread,
> the case never finishes and the run hangs.

A `std::stop_callback` registered on `context.stop_token()` can log but must
leave assertions to the test. If it starts a logging worker, capture the
context inside the callback and have the worker call `gentest::use_context()`
before the callback returns.

## Coroutines and async cases

In an [async case](async.md), gentest sets the context for the case's own
coroutines and for results delivered through a continuation. Use a guard on
worker threads that log or publish progress. While a worker holds a guard,
gentest waits for it instead of reporting that the case can't resume. Let the
worker acquire its guard before suspending the case.

```cpp
#include "gentest/async.h"
#include "gentest/test.h"

#include <latch>
#include <thread>

[[gentest::test]]
inline gentest::awaitable<> reply_arrives() {
    gentest::async::manual_event replied;
    std::latch                   started{1};

    std::jthread worker([&, context = gentest::current_context()] {
        auto guard = gentest::use_context(context);
        started.count_down();
        gentest::log("sending the reply");
        replied.set("reply");
    });

    started.wait();
    co_await replied.wait("reply");
}
```

A copied context alone doesn't keep the case alive. Without the latch, the case
can fail with `cannot resume async test` before the worker starts. If cancellation
can precede adoption, check `if (!gentest::current_context()) return;` immediately
after calling `use_context()` in the worker. A worker denied a guard must leave
without logging. For a single result, a
[guarded continuation](async.md#adapt-a-callback) can keep the case waiting
without a worker context.

## Context API

All of these are in `gentest/context.h`, which `gentest/test.h` includes, and in
`import gentest;`.

| Name | Meaning |
| --- | --- |
| `gentest::current_context()` | Returns the calling thread's `gentest::TestContext`, or an empty handle if none is active. |
| `gentest::use_context(context)` | Returns a `gentest::ContextGuard` that sets the context for this scope. The guard can't be copied or moved. |
| `TestContext::stop_token()`, `TestContext::stop_requested()` | Observe the stop request when the case ends or is cancelled. |

## Logging

`gentest::log(message)` records `message` on the current case and passes it to
every registered log sink right away. Where it ends up depends on the sinks and
the output options:

- The default sink prints each message as a line on stdout and flushes it, so
  a file or CI log also has the last messages before a hang or crash. Messages
  from a timed benchmark or jitter call are flushed when the case ends.
- With `--report-format=json` or `csv`, the default sink prints to stderr
  instead, so stdout holds only the measured report (see
  [Benchmarks](benchmarks.md)).
- With `--log-output=failures`, the default for `--output=compact` and
  `--output=failures-only`, the default sink stays quiet. The runner prints a
  failed case's messages to stderr instead. See
  [Running, debugging, and replaying tests](runner_workflows.md) for both options.
- Allure results attach each case's messages as `logs` (see [Reports](reports.md)).
- Sinks you add receive every message immediately, under every output option.

Logging never renews a progress watchdog; see [Notifications](notifications.md).

## Log sinks

A log sink receives every `gentest::log()` message. This `main()` copies all
messages into a file:

```cpp
// main.cpp
#include "gentest/log_sink.h"
#include "gentest/runner.h"

#include <fstream>

int main(int argc, char **argv) {
    std::ofstream file("test-logs.txt");
    auto          sink = gentest::add_log_sink(gentest::make_ostream_log_sink(file));
    const int     rc   = gentest::run_all_tests(argc, argv);
    sink.remove();
    return rc;
}
```

Because the program has its own `main()`, link `gentest::gentest` instead of
`gentest::gentest_main` (see [Embedding the runner](runner_api.md)):

```cmake
target_link_libraries(my_tests PRIVATE gentest::gentest gentest::gentest_runtime)
```

The sink functions are in `gentest/log_sink.h`, which `gentest/context.h`
includes:

| Function | What it does |
| --- | --- |
| `gentest::add_log_sink(sink)` | Registers a `std::shared_ptr<gentest::LogSink>` and returns a `gentest::LogSinkHandle`. A null pointer registers nothing and returns an inactive handle. |
| `gentest::make_ostream_log_sink(stream)` | Creates a sink that writes each message as one line to a `std::ostream`. It keeps a reference to the stream: remove the sink before the stream is destroyed. |
| `handle.remove()`, `gentest::remove_log_sink(handle)` | Unregisters the sink. Returns whether a sink was removed. |
| `handle.active()` | Returns whether the sink is registered. |
| `gentest::remove_all_log_sinks()` | Removes every sink, including the default stdout sink. |
| `gentest::restore_default_log_sink()` | Removes every sink and registers the default stdout sink again. |

To write your own sink, derive from `gentest::LogSink` and implement
`void write(std::string_view message) noexcept`. Keep these rules in mind:

- Workers can log at the same time, so `write()` may run on several
  threads at once. Synchronize inside it. The stream sink from
  `make_ostream_log_sink()` already does.
- The sink list has no lock. Add and remove sinks only while no other thread
  can call `gentest::log()`, for example in `main()` before `run_all_tests()`.
- A `LogSinkHandle` is a removal token, not a guard: destroying it leaves the
  sink registered. Move-assigning a handle onto one that is active aborts
  the process (`gentest: fatal: move-assigned over an active LogSinkHandle; call remove() first.`).

## Live output for async runs

When the selected cases include [async cases](async.md) and stdout is a
terminal, the runner shows a live view. Each running async case has a row with
its state: `RUNNING`, `YIELDED` or `SUSPENDED`, and for a waiting case, the
source location it waits at. Finished cases print their result line as usual.

Messages that async cases send to the default sink appear as the last lines of
their row instead of scrolling past; messages from other cases print above the
view. `--async-log-tail=N` sets how many lines a row shows (default 5; `0` shows
none). A finished row keeps only the count, such as `:: 2 log(s)`. Sinks you add
receive every message. To keep every message in the terminal, turn the live
view off.

The live view runs only with `--output=full` (the default) and
`--log-output=all`. These environment variables also control it:

| Variable | Effect |
| --- | --- |
| `GENTEST_ASYNC_LIVE=1` (or `true`, `yes`, `on`) | Shows the live view even when `CI`, `CODEX_CI` or `TERM=dumb` is set. Stdout must be a terminal either way; on Windows, one that accepts virtual terminal sequences. |
| `GENTEST_ASYNC_LIVE=0` (or `false`, `no`, `off`) | Plain output. |
| `GENTEST_NO_ASYNC_LIVE=1` (or `true`, `yes`, `on`) | Plain output. |
| `CI` or `CODEX_CI` with any non-empty value | Plain output, unless `GENTEST_ASYNC_LIVE=1`. |
| `TERM=dumb` | Plain output, unless `GENTEST_ASYNC_LIVE=1`. |

Flag values are all lowercase or all uppercase: `on` and `ON` work, `On`
doesn't. In plain output, async cases print their result lines like other
cases.

The same conditions turn off color: stdout that isn't a terminal, `CI`,
`CODEX_CI`, `TERM=dumb`, `GENTEST_NO_ASYNC_LIVE=1` or `GENTEST_ASYNC_LIVE=0`.
`GENTEST_ASYNC_LIVE=1` doesn't turn color back on. `--no-color`, `NO_COLOR` and
`GENTEST_NO_COLOR` turn off color alone; see [Command-line options](command_line.md).
