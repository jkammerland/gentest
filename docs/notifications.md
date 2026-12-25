# Notifications and progress watchdogs

Use a watchdog when a test or worker can hang. If a worker reports
`request validated` and then stalls, its parent can stop it and tell you
the last step it reached.

A `gentest::Notifier` reports progress. A monitor in another process enforces
the timeout, even if the worker blocks. Each unit of work, called a *subject*,
has its own deadline. One busy case cannot keep a stalled sibling alive.

- For a [death test](death_tests.md#run-a-death-test), pass `--inactivity-ms`
  to `gentest_supervise` and [report progress from the case](#report-progress-from-a-case).
- For ordinary tests, [connect the runner to a monitor](#watch-a-test-run).
- For a standalone program on macOS, Windows or Linux,
  [launch a watched process](#launch-a-watched-process). Neither side needs
  the test runner.

## Report progress from a case

Call `gentest::currentNotifier()` inside the case. Report completed work,
such as a batch of decoded records. A periodic heartbeat can hide a hang.

```cpp
#include <gentest/test.h>
#include <sstream>

[[gentest::test]]
inline void import_total() {
    using namespace gentest::asserts;
    const auto events = gentest::currentNotifier();
    std::istringstream input("12 18 25 45");

    int total = 0;
    for (int first, second; input >> first >> second;) {
        total += first + second;
        (void)events.progress("pair imported");
    }
    EXPECT_EQ(total, 100);
}
```

With no notifier configured, calls return `NotifyResult::disabled`. The same
case runs normally on its own. With a monitor, the last nonempty progress label
helps locate a stall. Logs, stdout, stderr and custom `notify()` messages
never renew a deadline.

### What the runner reports

The runner calls `start()` and `finish()` for each
[case occurrence](command_line.md) and for each shared fixture setup and
teardown. Use the handle you receive without changing its subject. Local
fixtures, nested async work and [worker threads](logging_and_threads.md)
report for their owning case or fixture. After the case finishes, calls on a retained
handle return `closed` without failing the run.

By default, fixture and measured phase boundaries report progress, as do
[async suspensions](#framework-events). A measurement loop counts as a
single phase. Report milestones inside long phases and synchronous work.

You can discard notification results in a case. For any rejection other than
`closed`, the runner finishes teardown and reports an infrastructure failure,
even for an `xfail` case.

### Quiet periods

If a step can legitimately take eight seconds without a progress report,
call `(void)events.allowSilenceFor(8s, "waiting for transfer")` before it
with `using namespace std::chrono_literals;` in scope. The next progress
report, including automatic progress, restores the normal timeout.

A `co_await` that suspends reports automatic progress, so it can end an
allowance requested just before it. To await through a quiet period, use a
[visitor that skips those suspensions](#framework-events).

An allowance **replaces** the current deadline. If the monitor receives a
request for eight seconds with two seconds left, the subject has eight
seconds left. A record received exactly at the deadline is too late.
Keep a separate [operation deadline](async.md#limit-how-long-a-test-waits)
to cancel the transfer itself.

## Watch a test run

Pass an unstarted notifier in `gentest::RunConfiguration` as the last
argument to `run_all_tests()` or `run_cases()`. On Linux, this `main.cpp`
connects to a [launcher that provides a pidfd channel](#linux-pidfd-channel).
Without the launcher's environment variables it runs the suite normally.

```cpp
#include <gentest/framework_events.h>
#include <gentest/notification_linux.h>
#include <gentest/runner.h>

int main(int argc, char **argv) {
    gentest::RunConfiguration config;
    config.notifier = gentest::notifierFromEnvironment();
    return gentest::run_all_tests(argc, argv, config);
}
```

For the [test target](writing_tests.md#a-first-test-file), supply your own
`main()` and replace the `gentest::gentest_main` link with these lines.

```cmake
target_sources(my_tests PRIVATE main.cpp)
target_link_libraries(my_tests PRIVATE
    gentest::gentest
    gentest::gentest_runtime
    gentest::notifications_linux)
```

With a [native channel](#launch-a-watched-process), use
`gentest::notifications_native` for the transport. In the child, assign
`config.notifier = gentest::Notifier(sink, identity, 1);` and call
`sink->close()` after the runner returns. Check both the runner result
and the return value of `close()`.

## Launch a watched process

### Run the native example

The [native example](../examples/notifications/native.cpp) launches itself
as a worker. From a repository build with tests enabled, run it once normally
and once with `--stall`.

```sh
cmake --build build/debug-system \
    --target gentest_native_notifications_example
build/debug-system/examples/notifications/gentest_native_notifications_example
build/debug-system/examples/notifications/gentest_native_notifications_example --stall
```

The first run exits successfully. In the second, the worker stalls after
validating a request. After 500 ms without progress, the parent asks it to
stop, terminates it after the grace period and exits with status 1.

```text
request validated no observed progress before inactivity deadline
```

### Native channel on macOS, Windows and Linux

Include `<gentest/notification_native.h>` and link
`gentest::notifications_native` in the parent and child. The example uses
a small [launcher](../examples/notifications/native_child.h) called
`example::Child` to transfer the producer endpoint to the worker in
`argv[2]`. Both sides use the same nonzero producer ID and generation.

The parent closes its copy of the producer endpoint after launch so it can
detect a disconnect. `monitorNativeProcess()` runs on the calling thread.
Collect the child afterwards and check both its status and the watchdog
verdict. The child starts and finishes its own subject, then closes the
sink to acknowledge cleanup.

```cpp
#include "native_child.h"
#include <chrono>
#include <utility>

int main(int argc, char **argv) {
    using namespace std::chrono_literals;
    constexpr gentest::ProducerIdentity identity{1, 1};

    if (argc == 3) {
        auto sink = gentest::NativeNotificationSink::attach(
            example::inheritedEndpoint(argv[2]), identity);
        gentest::Notifier request(sink, identity, 1);
        if (request.start("request") != gentest::NotifyResult::accepted ||
            request.progress("request validated") != gentest::NotifyResult::accepted)
            return 1;
        return request.finish() == gentest::NotifyResult::accepted && sink->close() ? 0 : 1;
    }

    auto channel = gentest::NativeNotificationChannel::create();
    example::Child child(std::span(argv, 1), "--run", channel.producer.get());
    channel.producer = {};

    auto outcome = gentest::monitorNativeProcess(
        std::move(channel.monitor), child.get(), identity, {.inactivityTimeout = 500ms},
        {.startupTimeout = 5s, .workTimeout = 30s, .cleanupTimeout = 2s});
    const bool success = child.succeeded();
    return success && !outcome.failure ? 0 : 1;
}
```

For concurrent requests in a standalone worker, use `request.forSubject(id)`
with a fresh nonzero ID for each request. Runner-owned case handles reject
changes of subject. Copies of a handle share its subject. To send data
without renewing a deadline, use `request.notify("status", "decoding")`
with a nonempty topic.

#### Process ownership

The launcher owns the child and any descendants.
On macOS and Linux, keep the direct child waitable. Do not ignore `SIGCHLD`
or let another thread reap it while the monitor runs. On Windows, pass a
process handle with query, synchronize and terminate access. The monitor
supervises only that process. The launcher must still clean up if setup
throws or shutdown reaches its cutoff.

A child created with `fork()` alone cannot use the parent's sink. Attach
a new one to the endpoint of another channel.

### Choose timeouts

Both transports use `gentest::WatchdogConfig`. Set a positive
`inactivityTimeout` longer than the expected gap between milestones.
`maximumSilence` caps each quiet period at five minutes by default.
`maximumSubjects` limits active subjects and remembered producer IDs to
256 each by default.

`gentest::NativeWatchdogOptions` also limits the whole worker.

| Option | Default | What must happen within the interval |
| --- | --- | --- |
| `startupTimeout` | 5 s | The first subject must start. |
| `workTimeout` | 60 s | Finish work, measured from the first start. Progress and quiet periods cannot extend this limit. |
| `cleanupTimeout` | 2 s | After the last subject finishes, close the sink and exit or start another subject. |
| `shutdownGrace` | 250 ms | After a failure, stop cooperatively before forced termination. |
| `shutdownCutoff` | 2 s | Complete shutdown after failure, including the grace period. |

Use positive intervals up to 365 days. Only the grace period can be zero,
and it must be shorter than the cutoff. Check
`sink->stopRequested()` during work to clean up cooperatively. It also
returns true after the sink fails or loses its monitor. After the
grace period the monitor uses `SIGKILL` or `TerminateProcess` to end a
blocked child.

### Linux pidfd channel

Use `gentest::notifications_linux` and `<gentest/notification_linux.h>`
when the launcher already manages Linux process descriptors or needs
a monitor on a separate thread. The [Linux example](../examples/notifications/README.md)
shows the commands and output. Its [launcher](../examples/notifications/service.cpp)
also demonstrates descriptor transfer and collection.

1. Create a `gentest::LinuxNotificationChannel` with `create()`. Map the
   producer descriptors into the child and set both variables below,
   replacing inherited values.
2. After launching, close both descriptors returned by `channel.releaseProducer()`
   in the parent. Open a pidfd for the child.
3. Start the monitor. It duplicates the pidfd. The launcher keeps
   responsibility for reaping the child.

```cpp
using namespace std::chrono_literals;
gentest::WatchdogMonitor monitor(
    channel.releaseMonitor(), identity, {.inactivityTimeout = 500ms});
monitor.setProcessOwner(pidfd);
::close(pidfd);
monitor.start();
```

| Child variable | Example | Meaning |
| --- | --- | --- |
| `GENTEST_NOTIFY_FDS` | `200,201` | Inherited `AF_UNIX` `SOCK_SEQPACKET` socket and fault eventfd. |
| `GENTEST_NOTIFY_ID` | `1,1` | Producer ID and generation matching the monitor. |

In the child, call `gentest::notifierFromEnvironment()` once and keep the
result. It adopts the descriptors, marks them close-on-exec and removes
the variables. Missing both variables disables reporting. Partial or
malformed configuration throws. After `fork()`, attach a new sink to fresh
descriptors. The experimental [network harness](../experimental/harness/README.md)
sets up this channel for programs with `Program::watchdog`.

### The Linux process monitor

After `waitpid()`, call `monitor.finish()` and then `monitor.close()` to
drain pending records. Check `monitor.outcome().failure` and the child's
exit status. **Closing or destroying a started monitor without first calling
`finish()` requests stop.** Use `disarm()` to suspend inactivity enforcement
during owner-directed shutdown while still receiving records.

The Linux monitor applies the inactivity timeout during startup and gaps
between subjects. On failure it sends `SIGTERM` or signals the optional
stop eventfd passed to `setProcessOwner(pidfd, stopEventFd)`. After
`shutdownGrace` (default 1 s) it sends `SIGKILL` to the process or to
the targets registered with `addEscalationPidfd()`. Set `shutdownCutoff`
(default 2 s) longer than the grace period.

A failed monitor also disconnects the producer. The sink's `status()` becomes
`transport_error` and it rejects further records without waiting, so a run
that handles the stop request has the whole grace period for teardown and
reports.

## Diagnose a failed run

Start with `WatchdogFailure::code` and `detail`. For a stalled subject,
`subject`, `sequence` and `label` identify the last observed progress.
Check whether the worker finished its subjects and closed the channel before
exiting. A clean process exit alone cannot establish that the work finished.

The native outcome keeps the first failure. `subjectsFinished` reflects the
state at that point. `cleanupAcknowledged`, `transportClosed` and
`processExited` can still become true during shutdown. `shutdownTimedOut`
indicates the launcher needs to check for a surviving child.

For live diagnostics, pass a `gentest::NotificationObserver` to the monitor.
Copy any data you need from `onNotification()` before returning.
`onExpired()` receives the failure. Callbacks run serially on a separate
thread and must return promptly. Never call `close()` from a callback.

When the observer queue is full, the monitor waits up to 250 ms for a callback
to return, which slows the producer down. A callback that throws or blocks for
longer fails observation. A blocked callback delays enforcement by at most that
wait, but it can delay the monitor's return.

If callbacks stay slower than the reports, another limit can fail first, such
as the producer's queue or its `close()` timeout. `detail` then adds that the
observer had fallen behind.

## Framework events

To customize automatic progress, set `RunConfiguration::frameworkEvents`.
For example, a polling loop that repeatedly yields could keep a stalled
case alive. This visitor excludes yields while keeping the default progress
reports for other suspensions.

```cpp
#include <gentest/framework_events.h>

struct SelectiveProgress final : gentest::FrameworkEventVisitor {
    void onSuspend(const gentest::FrameworkEvent &event) noexcept override {
        if (event.suspension != gentest::SuspensionKind::yield)
            FrameworkEventVisitor::onSuspend(event);
    }
};
```

Assign `config.frameworkEvents = std::make_shared<SelectiveProgress>();`
before starting the run. The default `onSuspend` reports at most once per
subject per `suspendProgressInterval` (default 1 ms). Keep the interval well
below the inactivity timeout. Zero reports every suspension. A suspension
means the coroutine reached a registration point, even if it resumed
immediately.

The [visitor hooks](../include/gentest/framework_events.h) for runs, cases,
fixtures, phases and suspensions execute synchronously. Keep them short,
nonblocking and `noexcept`. Do not reenter the runner. Event views last
only for the callback, and worker threads can invoke hooks concurrently.

## Transport limits and wire format

Both transports queue 256 records per producer and observer by default.
Set the producer capacity in `attach()` and `observerCapacity` in the monitor
options. `accepted` means queued locally. Keep the receiver running while
`close()` drains the producer (default 1 s). Check the sink's `status()`
for errors such as `queue_overflow`. The Linux sink can combine identical
pending progress reports for the same subject. A full observer queue
[holds the monitor back](#diagnose-a-failed-run) before it fails the run.

Reports from your code never wait. The runner waits up to five seconds for
half of the queue to be free before it publishes its own records, so a run
of very short cases does not overflow it. If the monitor stays stuck, the
run fails with an infrastructure failure and no longer waits.

`gentest_supervise --inactivity-ms` reads a separate queue of 256 records
every few milliseconds. When it is half full, a progress report replaces the
subject's previous one instead of taking another slot.

For a custom transport, include `<gentest/notification.h>` and link
`gentest::notifications`. `import gentest;` exports the portable and
framework APIs. Include platform transport headers separately.

- A `NotificationSink` must copy borrowed data before accepting a record
  and assign increasing sequence numbers per producer generation. Use
  `encodeNotification()` and `decodeNotification()` for the
  [wire format](../include/gentest/notification.h). Each record fits in
  4096 bytes including the header. If its queue is bounded, override
  `awaitCapacity()` so that the runner can wait for room. Once it returns
  false, the runner stops waiting for the rest of the run.
- To track deadlines yourself, feed `WatchdogModel::accept()` and
  `advance()` monotonic time. Schedule the next check with `nextDeadline()`.
  The model retains the first failure but cannot stop a process on its own.
  A newer generation's `start()` retires the previous generation's subjects.
  Both process monitors expect one fixed identity.
