# Stop a stalled worker

A child process reports its progress. When the reports stop, the parent's watchdog
ends the child and reports a failure. The programs here use only gentest's
notification libraries, without the test runtime.

| Program | Platforms | Source |
| --- | --- | --- |
| `native_watchdog` | Linux, macOS, Windows | [native.cpp](native.cpp), explained in [Launch a watched process](../../docs/notifications.md#launch-a-watched-process) |
| `linux_watchdog` | Linux | [service.cpp](service.cpp), explained below |

## Build and run

From the repository root, build against [an installed gentest](../README.md#build-one-example).

```bash
cmake \
  -S examples/13_notifications \
  -B build/notifications \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest
cmake --build build/notifications
build/notifications/linux_watchdog
build/notifications/linux_watchdog --stall
```

The first run completes and exits with status 0. The parent prints each
notification it receives; the last one is the `finish()` record, whose payload
is empty:

```text
notification 1: example service
notification 2: processing a request
notification 3: request complete
notification 4:
```

With `--stall`, the child stops reporting and spins without yielding. After the
500 ms inactivity timeout, the watchdog terminates the child, and the parent
reports the failure and exits with status 1:

```text
notification 1: example service
notification 2: processing a request
watchdog failure 0: example service no observed progress before inactivity deadline
service failure 0: example service no observed progress before inactivity deadline
```

## How it works

[service.cpp](service.cpp) runs as both parent and child:

1. The parent creates a `LinuxNotificationChannel` and starts itself again with
   `--service`. It maps the channel's producer socket and fault eventfd to
   descriptors 200 and 201 in the child and names them in the child's
   environment (`GENTEST_NOTIFY_FDS=200,201`, `GENTEST_NOTIFY_ID=1,1`).
2. The child attaches with `gentest::notifierFromEnvironment()`, starts a
   subject, sends a status notification, reports progress and finishes.
3. The parent gives the child's pidfd to a `WatchdogMonitor` with a 500 ms
   inactivity timeout and a `ConsoleObserver` that prints each record. When
   the timeout expires, the monitor sends the child `SIGTERM`, and `SIGKILL`
   if it hasn't exited after the 100 ms shutdown grace. The parent waits for
   the child, then reads the monitor's outcome.

The parent owns the launch, the descriptor transfer and the reaping of its
child. A program that embeds the transport takes on the same jobs.

For the notification and watchdog API, see
[Notifications and progress watchdogs](../../docs/notifications.md). To
supervise programs inside a test, the
[Linux network harness](../../docs/network_harness.md) can
attach a watchdog to each program it launches.
