# Experimental Linux network harness

Run real UDP programs on one Linux machine. Give each peer its own network
stack and put NAT, firewall rules or traffic shaping between peers. Your test
can still start and stop the programs when the network drops every packet.

Build the experimental harness from source. Installed packages omit the
harness targets. Its API may change.

To drop, delay or reorder UDP between two ordinary programs, also on Windows
and macOS, use the [UDP relay](../../docs/udp_relay.md).

## Requirements

- Linux 5.11 or newer, glibc 2.34 or newer, and unprivileged user namespaces.
  Ubuntu 23.10 and newer restrict them. Allow them until the next boot with
  `sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0`.
- A C++20 compiler with exceptions enabled.
- On `PATH`: `unshare` (util-linux), `ip` and `tc` (iproute2), `nft`
  (nftables) and `sysctl` (procps). Fedora packages `tc` as `iproute-tc`.
- Kernel support for veth, bridges, conntrack and NAT, nftables and netem. Some
  Ubuntu cloud kernels ship netem in `linux-modules-extra-$(uname -r)`.
- To build the harness tests or your own tests: everything a gentest source
  build with codegen needs, including the LLVM and Clang development packages
  (see [Install gentest on Linux](../../docs/install/linux.md)).

## Build and run the harness tests

From the gentest source tree, build the tests and their helper programs together.

```bash
cmake --preset=debug-system \
    -B build/harness \
    -DGENTEST_BUILD_HARNESS=ON \
    -DGENTEST_ENABLE_PACKAGE_TESTS=OFF \
    -DCMAKE_C_COMPILER=clang \
    -DCMAKE_CXX_COMPILER=clang++

cmake --build build/harness \
    --target experimental/harness/all
ctest --test-dir build/harness \
    -L '^harness$' \
    --output-on-failure \
    --no-tests=error
```

To try a network with several peers, [run the UDP ring](#run-the-udp-ring).

## Write a test

Link the test to `gentest::harness` and each peer to `gentest::harness_client`.
Pass the executable paths to the test so it can launch them from any directory.

```cmake
include(CTest)
set(GENTEST_BUILD_HARNESS ON)
set(GENTEST_BUILD_CODEGEN ON)
add_subdirectory(path/to/gentest gentest)

add_executable(udp_peer peer.cpp)
target_link_libraries(udp_peer PRIVATE gentest::harness_client)

add_executable(network_tests cases.hpp)
target_link_libraries(network_tests PRIVATE gentest::gentest_main gentest::harness)
target_compile_definitions(network_tests PRIVATE
    HARNESS_SUPERVISOR="$<TARGET_FILE:gentest_harness_supervisor>"
    PEER="$<TARGET_FILE:udp_peer>")
add_dependencies(network_tests udp_peer)
gentest_attach_codegen(network_tests)
gentest_discover_tests(network_tests)
```

The test in `cases.hpp` connects two nodes, launches a program on each, waits
until both report ready, tells them to start and checks how they exit:

```cpp
#pragma once

#include "gentest/harness.h"
#include "gentest/test.h"

#include <chrono>

namespace network {

using namespace gentest;
using namespace gentest::async;
using namespace gentest::harness;
using namespace std::chrono_literals;

[[gentest::test]]
inline auto two_peers() -> awaitable<> {
    SessionSpec spec;
    spec.supervisor     = HARNESS_SUPERVISOR;
    spec.topology.nodes = {{.name = "peer_a"}, {.name = "peer_b"}};
    spec.topology.links = {{
        .left  = {.node = "peer_a", .interface = "eth0", .address = "10.0.0.1/30"},
        .right = {.node = "peer_b", .interface = "eth0", .address = "10.0.0.2/30"},
    }};
    spec.programs = {{"peer_a", {PEER}, {}, {}}, {"peer_b", {PEER}, {}, {}}};

    auto session = co_await Session::start(std::move(spec));
    co_await when_all(session.launch(0), session.launch(1));

    auto ready = co_await wait_for(when_all(session.receive(0), session.receive(1)), 5s);
    assert_true(ready.ready(), "peers did not become ready");
    session.send(0, {7, "begin"});
    session.send(1, {7, "begin"});
    auto [a, b] = co_await when_all(session.wait(0), session.wait(1));
    expect_true(a.succeeded(), a.standardError);
    expect_true(b.succeeded(), b.standardError);
    co_await session.stop();
}

} // namespace network
```

The child program in `peer.cpp` opens its channel, reports that it is ready,
waits for the start message with a deadline, runs its network code and exits:

```cpp
#include "gentest/harness_client.h"

#include <chrono>

int main() {
    using namespace std::chrono_literals;
    auto channel = gentest::harness::Channel::fromEnvironment();
    channel.send({1, "ready"});
    const auto start = channel.receive(std::chrono::steady_clock::now() + 10s);
    // Exercise the application's real network code here.
    return start.tag == 7 ? 0 : 1;
}
```

[tests/peer.cpp](tests/peer.cpp) is a fuller child program with UDP send and
receive modes.

- Use each program's index in `SessionSpec::programs`. Each program allows
  one pending `receive()` at a time.
- Wait for a readiness message before sending work. A successful `launch()`
  only means the process exists.
- Use `wait()` for the exit status and the tail of each output stream.
  To check a running peer, use `inspect()` and read its `running` field.
- Keep the session alive until its operations finish. Call `stop()` explicitly
  to see cleanup errors.

[Session operations](DESIGN.md#session-operations) covers `signal()`,
`execute()`, cancellation and the other details.

## Run a session with deadlines

`run_session()`, from `gentest/harness_run.h`, starts a session, runs your
callback and always cleans up, each with an absolute deadline:

```cpp
#pragma once

#include "gentest/harness_run.h"

#include <chrono>
#include <stdexcept>

inline auto checkWorkers(gentest::harness::SessionSpec spec) -> gentest::awaitable<> {
    using namespace gentest::harness;
    using namespace std::chrono_literals;
    const auto started = std::chrono::steady_clock::now();

    co_await run_session(
        std::move(spec), RunOptions{started + 50s, started + 55s},
        [](Session &session) -> gentest::awaitable<> {
            co_await session.launch(0);
            auto result = co_await session.wait(0);
            if (!result.succeeded()) {
                throw std::runtime_error("worker failed");
            }
        });
}
```

`run_session()` cancels the callback at `RunOptions::work_deadline`, always
cleans up by `cleanup_deadline`, and throws `SessionRunError` if either step
fails. Await it directly, not inside `wait_until()`, and check each
`ProcessResult` yourself.
[Deadlines with run_session](DESIGN.md#deadlines-with-run_session) has the full
rules.

## Per-program progress watchdogs

Set `Program::watchdog` to fail the session when a program stops reporting
progress. Here `WORKER` is the path of the child program, passed like `PEER`
above:

```cpp
using namespace std::chrono_literals;

gentest::harness::Program worker{
    .node = "worker",
    .argv = {WORKER},
    .watchdog = gentest::WatchdogConfig{
        .inactivityTimeout = 2s,
        .maximumSilence = 10s,
        .maximumSubjects = 16,
    },
};
```

The child links `gentest::notifications_linux`, attaches once with
`gentest::notifierFromEnvironment()`, and reports progress on its own
operation:

```cpp
#include <gentest/notification_linux.h>

int main() {
    auto notifications = gentest::notifierFromEnvironment();
    const auto accepted = [](gentest::NotifyResult result) {
        return result == gentest::NotifyResult::accepted ||
               result == gentest::NotifyResult::disabled;
    };
    if (!accepted(notifications.start("worker request"))) {
        return 1;
    }

    // Advance the application operation, then report that specific progress.
    if (!accepted(notifications.progress("request processed"))) {
        return 1;
    }
    return accepted(notifications.finish()) ? 0 : 1;
}
```

The watchdog runs from launch. When a subject stops reporting progress, the
session fails and every program is torn down. Acknowledge a finished program
with `wait()` or `inspect()`, and don't set `GENTEST_NOTIFY_FDS` or
`GENTEST_NOTIFY_ID` yourself. A program that runs gentest cases can pass the
notifier to `RunConfiguration`. [Watchdogs](DESIGN.md#watchdogs) has the
details, and
[Notifications and progress watchdogs](../../docs/notifications.md) covers the
notification API.

## Limits

Run trusted programs only. Each peer keeps your filesystem permissions.
A session supports up to 16 nodes and 16 programs. Launch each program once.

Give CTest a `TIMEOUT` longer than the session cleanup deadline. Cancellation
cannot interrupt blocking code or guarantee that the kernel reaps a process.

For larger workloads, check the [channel limits](DESIGN.md#shared-memory-channels)
and [descriptor and output limits](DESIGN.md#child-descriptors-output-files-and-resource-limits).

## Run the UDP ring

The [Boost.Asio UDP ring](examples/ring/) connects 3 to 16 peers. Install
Boost 1.85 or newer headers, then reuse the [harness build](#build-and-run-the-harness-tests).
For a vcpkg build, select the `harness-asio` manifest feature.

```bash
cmake -S . \
    -B build/harness \
    -DGENTEST_BUILD_RING_EXAMPLE=ON
cmake --build build/harness \
    --target gentest_ring_example
ctest --test-dir build/harness \
    -R '^harness_asio_ring$' \
    --output-on-failure \
    --no-tests=error
```

[How the ring works](DESIGN.md#the-ring-example) explains what each peer
sends and how the test checks delivery.

For a two-gateway NAT test, see [the test cases](tests/cases.cpp) and
[their network setup](examples/support/two_nat.h).
