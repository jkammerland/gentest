# Owning a child process

Use `gentest::Process` when a test needs to start a local worker, interact
with it and check how it exited. For a helper launched by a script, use
[`gentest_supervise run`](#supervise-a-standalone-program). To verify that
a test body crashes, write a [death test](death_tests.md). To run functions of
the test itself in several processes, use a [team](team.md).

## Run a worker and check its result

The [process example](../examples/11_process_owner/) uses Python as a worker.
From the repository root, with gentest installed and visible to CMake, run
both the service and coroutine cases.

```bash
cmake \
  -S examples/11_process_owner \
  -B build/process_owner \
  -G Ninja
cmake --build build/process_owner
ctest \
  --test-dir build/process_owner \
  --output-on-failure
```

For your own test target, link `gentest::process` alongside
`gentest::gentest_main`. The [example's CMake file](../examples/11_process_owner/CMakeLists.txt)
defines `PROCESS_PYTHON` as the Python interpreter path. A standalone C++
program can link just `gentest::process`.

Pass the executable and arguments as separate UTF-8 strings. For a short
command, call `wait()` and check how the worker finished before interpreting
its status.

```cpp
#include <gentest/process.h>
#include <gentest/test.h>

[[gentest::test]]
inline void worker_status() {
    using namespace gentest::asserts;

    // CMake sets PROCESS_PYTHON to the Python interpreter path.
    gentest::Process child({.command = {PROCESS_PYTHON, "-c", "raise SystemExit(7)"}});
    const auto &result = child.wait();
    ASSERT_TRUE(result.exit == gentest::ProcessExit::exited);
    EXPECT_EQ(result.status, 7UL);
}
```

An empty command or stale marker throws before launch. A launch failure
gives `launchFailed` and a diagnostic. A child that starts
and exits retains its exit code or POSIX termination signal in `status`.
`success()` requires readiness, a zero exit code and no stream or cleanup
errors. Copy the result if it needs to outlive the process owner.

## Start and stop a service

A server can start before its port is ready. Give it a fresh path where
it creates a regular file once it can accept requests. Give it a second
fresh path to watch for a shutdown request. Use distinct absolute paths
inside a private directory on a local filesystem. Leave both files in place
once created, including during shutdown. Remove them after the owner has
finished waiting for the worker.

In the [service case](../examples/11_process_owner/cases.cpp), `work` is a
`gentest::TemporaryDirectory` fixture. The Python worker in `program` creates
the readiness file and waits for the stop file. The example's `utf8()`
helper converts the paths for the argument list.

```cpp
// The example supplies program, utf8() and the PROCESS_PYTHON path.
const auto ready = work.path() / "ready";
const auto stop = work.path() / "stop";
gentest::Process child({
    .command = {PROCESS_PYTHON, "-c", program, utf8(ready), utf8(stop)},
    .readyFile = ready,
    .stopFile = stop,
});
ASSERT_TRUE(child.waitReady());
EXPECT_TRUE(child.stop().success());
```

- **Startup.** Without a readiness path, launch counts as ready. Otherwise
  the worker has `startupTimeout` (default 10 s) to publish readiness.
  `waitReady()` returns false if the process finishes first. Readiness
  records a past event, so the service may already have exited.
- **Work.** The work `timeout` (default 30 s) starts at readiness. The owner
  enforces both deadlines independently of the test thread.
- **Shutdown.** `stop()` requests shutdown and waits. With a stop path,
  the owner creates the file and allows up to `grace` (default 1 s) within
  the active deadline. Without one it forces termination immediately.
  Destruction also stops and joins the worker, including during unwinding.

For several services, call `requestStop()` on each before waiting on any.
It is safe to repeat. Check each result's `cleanupErrors` alongside the
primary failure.

In a [coroutine](async.md), check `ready()` and `finished()` between awaits.
For example, after requesting shutdown, let other tests run while waiting.

```cpp
child.requestStop();
while (!child.finished())
    co_await gentest::async::sleep_for(std::chrono::milliseconds(2));
const auto &result = child.wait();
```

## Capture diagnostics

To keep the first 4 KiB of stderr while discarding stdout, configure the
streams independently. `nullInput` gives the child EOF on stdin.

```cpp
// CMake sets PROCESS_PYTHON to the Python interpreter path.
gentest::Process tool({
    .command = {PROCESS_PYTHON, "-c", "import sys; sys.stderr.write('warning')"},
    .nullInput = true,
    .standardOutput = gentest::ProcessStream::discard,
    .standardError = gentest::ProcessStream::capture,
    .captureLimit = 4096,
});
const auto &result = tool.wait();
ASSERT_TRUE(result.success());
EXPECT_EQ(result.standardError.bytes, "warning");
```

Each captured stream retains up to `captureLimit` raw bytes (default 65536).
It continues draining on overflow and sets `truncated`. Truncation alone
does not fail the run. Check `error` for read failures. Discard sensitive
streams.

By default, the child inherits the parent's streams, working directory and
environment. The constructor returns once the launch has succeeded or failed,
so a scoped change can end right after it. Set `workingDirectory` to an
absolute path or `environment` to a replacement map. An empty map clears the
environment. Use an absolute executable path when changing either setting.
On Windows include required variables such as `SystemRoot` and avoid duplicate
names differing only in case.

## Supervise a standalone program

Use this command when a script owns the helper. The helper below publishes
readiness and exits successfully. The caller supplies and removes the
private directory. The work deadline starts when the supervisor sees
the readiness file.

```bash
(
  work=$(mktemp -d) || exit 1
  trap 'rm -f "$work/ready"; rmdir "$work"' EXIT
  gentest_supervise run \
    --ready-file "$work/ready" \
    --startup-timeout-ms 5000 \
    --timeout-ms 3000 \
    -- python3 \
    -c 'import pathlib, sys; pathlib.Path(sys.argv[1]).touch()' "$work/ready"
)
```

For a long-running helper, supply `--stop-file PATH` and `--grace-ms N`
before `--` and give the helper the same stop path. To stop it, the
controller creates a regular file there. Both files must remain in place
until `gentest_supervise` exits, even if the helper exits immediately.
The controller can then remove them. The supervisor enforces the earlier
of the grace and active deadlines.

| Exit code | Meaning |
| --- | --- |
| 0 | The helper became ready and exited successfully. |
| 1 | It exited early or unsuccessfully. |
| 124 | A deadline or grace period expired. |
| 125 | Invocation or supervision failed, including unconfirmed cleanup. |

## What cleanup covers

Windows uses a kill-on-close Job Object. On POSIX a guardian kills the
process group when the owner's pipe closes, even if the owner dies.
Descendants that leave the group escape cleanup. Inherited pipe writers
can delay it, so follow a fork promptly with an exec. Keep `SIGCHLD`
waitable and let the library reap its own children.

Both `gentest::Process` and `gentest_supervise run` check for child exit
before enforcing a deadline. An exit already visible at that check takes
precedence, even if the operating system woke the supervisor late. If the
child is still running, the next wait is capped at the earliest deadline.

Forced cleanup waits up to two seconds for the Windows job or two seconds
each for the POSIX child and guardian. A timeout can leave a POSIX child
waitable. Use positive durations that fit in a signed 32-bit millisecond
count. Deadlines cannot bound OS launch or filesystem calls.

For [progress watchdogs](notifications.md#launch-a-watched-process),
use a launcher that coordinates reaping with the monitor. To lose or delay
UDP packets between children, use the [UDP relay and network](udp_relay.md).
For separate Linux network stacks see the [network harness](network_harness.md).
