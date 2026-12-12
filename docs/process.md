# Owning a child process

Use `gentest::Process` when a test needs its own local worker. For example, a
server can create a readiness file after binding its port and exit when it
sees a stop file. Give each test a private directory for both paths.

```cpp
#include <gentest/process.h>
#include <gentest/runner.h>
#include <gentest/temporary_directory.h>

[[gentest::test]]
inline void service(gentest::TemporaryDirectory &work) {
    using namespace gentest::asserts;
    const auto ready = work.path() / "ready";
    const auto stop = work.path() / "stop";
    const auto utf8 = [](const auto &path) {
        const auto bytes = path.u8string();
        return std::string(bytes.begin(), bytes.end());
    };
    gentest::Process server({.command = {"my-server", utf8(ready), utf8(stop)},
                             .readyFile = ready, .stopFile = stop});
    ASSERT_TRUE(server.waitReady());
    // Send requests to the server here.
    EXPECT_TRUE(server.stop().success());
}
```

Link the native CMake target with `target_link_libraries(my_tests PRIVATE
gentest::process gentest::gentest_main)`. The process library itself needs
neither the test runner nor a network namespace. A standalone program can
link just `gentest::process`. See the [complete example](../examples/process_owner/).

## Startup and completion

Pass the executable and arguments as separate UTF-8 strings. By default the child
inherits the working directory, environment and standard streams. Supply fresh, distinct
absolute paths on a local filesystem. An empty command or stale marker throws before a worker
starts. The caller owns the directory and keeps both paths valid through cleanup.

The worker launches the child and enforces deadlines independently. With no
readiness path, launch counts as ready. Otherwise the child must create a regular
file within `startupTimeout` (default 10 seconds). The work `timeout` (default
30 seconds) starts at readiness. Durations must be positive and fit in a signed
32-bit millisecond count. `waitReady()` returns false on completion without
readiness. Readiness records an event and does not guarantee continued liveness.

Use `wait()` for natural completion. In a coroutine, check `ready()` and
`finished()` between awaits. For example, after `requestStop()`, wait for completion as follows.

```cpp
while (!server.finished())
    co_await gentest::async::sleep_for(std::chrono::milliseconds(2));
const auto &result = server.wait();
```

`wait()` and `stop()` return references valid for the lifetime of the owned
state. Copy the result to retain it. Inspect `exit` first. A failed launch
produces `launchFailed` with a diagnostic. Natural completion retains the exit
code or POSIX signal in `status`, even before readiness. `success()` requires
readiness, exit code zero and no cleanup errors.

## Launch settings and output

For example, to retain the first 4 KiB of a tool's diagnostics while discarding
its normal output, configure the streams independently.

```cpp
gentest::Process tool({.command = {"my-tool", "--check"},
                       .workingDirectory = work.path(),
                       .nullInput = true,
                       .standardOutput = gentest::ProcessStream::discard,
                       .standardError = gentest::ProcessStream::capture,
                       .captureLimit = 4096});
const auto &result = tool.wait();
const auto &diagnostics = result.standardError;
```

Use an absolute working directory. To replace the child's entire environment,
assign a map of UTF-8 names and values to `ProcessOptions::environment`. An
empty map clears the environment. Include any values the program needs, such
as `SystemRoot` on Windows. Duplicate names differing only in case cause
`launchFailed` on Windows. Use an absolute executable path when changing the
environment or directory to avoid platform-specific search rules. These
settings leave the parent unchanged.

`nullInput` supplies EOF on standard input. Each output stream can inherit
the caller's descriptor, discard data, or capture raw bytes in memory. Capture
drains both pipes during execution. Each stream retains up to `captureLimit`
bytes (default 65536), sets `truncated` on overflow and continues draining.
Read `bytes`, `truncated` and `error` on the corresponding result after the
worker finishes. Truncation alone does not fail a successful child. A read
error makes `success()` false. Capture excludes output written after the
owned scope has been retired. Use discard for sensitive streams.

## Stopping and cleanup

`requestStop()` is idempotent. The worker creates the stop file and gives the
child up to `grace` (default one second) to exit, within the active deadline.
Without a stop path it terminates the scope immediately. `stop()` requests
stop and waits. Destruction does the same, including during stack unwinding.
Call `stop()` explicitly to inspect the outcome. For several children request
stop on all of them before waiting on each. Check each `cleanupErrors` list
alongside its primary result.

On Windows the process belongs to a kill-on-close Job Object. On POSIX a
guardian watches the owner's pipe and kills the process group on EOF. This
covers owner death while the service is running. Descendants that leave the
group escape this scope. Avoid forking an owner without promptly executing
another program, because inherited pipe writers can delay EOF. Leave SIGCHLD
waitable and let the library reap its own children. Forced cleanup waits up
to two seconds for the Windows job or two seconds per direct child and guardian
on POSIX. If the OS cannot finish termination in time, cleanup reports an
error and a POSIX child can remain waitable. Deadlines do not bound OS launch
or filesystem calls.

Use [notifications](notifications.md) to track application progress. A monitor
that requires an unreaped process handle needs a launcher that coordinates
reaping with the monitor. For Linux network topologies use the
[experimental harness](../experimental/harness/README.md).
