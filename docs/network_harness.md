# Linux network harness

Run real programs on one Linux machine, each with its own network stack. Put
links, NAT, firewall rules or packet loss between them. Your test can still talk
to the programs when the network drops every packet.

To lose, delay or reorder UDP between two ordinary programs, also on Windows
and macOS, use the [UDP relay](udp_relay.md).

## Run the example

The [network example](../examples/network_harness/) runs a UDP client and a
server on two nodes, each with its own network stack, and cuts the link between
them. From the repository root, with gentest installed and visible to CMake:

```bash
cmake \
  -S examples/network_harness \
  -B build/network_harness \
  -G Ninja
cmake --build build/network_harness
ctest \
  --test-dir build/network_harness \
  --output-on-failure
```

It needs:

- Linux 5.11 or newer with unprivileged user namespaces. Ubuntu 23.10 and newer
  restrict them. Allow them until the next boot with
  `sudo sysctl -w kernel.apparmor_restrict_unprivileged_userns=0`.
- On `PATH`: `unshare` (util-linux), `ip` and `tc` (iproute2), `nft`
  (nftables) and `sysctl` (procps). Fedora packages `tc` as `iproute-tc`.
- Kernel support for veth, bridges, conntrack and NAT, nftables and netem. Some
  Ubuntu cloud kernels ship netem in `linux-modules-extra-$(uname -r)`.

Gentest builds the harness on Linux with glibc 2.34 or newer and C++ exceptions.
Elsewhere the package doesn't contain it.

## Write a test

Link the test to `gentest::harness` and each program to
`gentest::harness_client`. Pass the program's path to the test.

```cmake
include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(udp_peer peer.cpp)
target_link_libraries(udp_peer PRIVATE gentest::harness_client)

add_executable(network_tests cases.hpp)
target_link_libraries(network_tests PRIVATE gentest::gentest_main gentest::harness)
target_compile_definitions(network_tests PRIVATE PEER="$<TARGET_FILE:udp_peer>")
add_dependencies(network_tests udp_peer)

gentest_attach_codegen(network_tests)
gentest_discover_tests(network_tests PROPERTIES TIMEOUT 60)
```

A `SessionSpec` describes the network and the programs. `runSession()` builds
the network, runs your callback, then stops every program and removes the
network, also when the callback fails:

```cpp
#include "gentest/harness.h"
#include "gentest/test.h"

using namespace gentest;
using namespace gentest::asserts;
using namespace gentest::harness;
using namespace std::chrono_literals;

[[gentest::test]]
inline auto answers_ping() -> awaitable<> {
    SessionSpec spec{
        .topology = {.nodes = {{.name = "client"}, {.name = "server"}},
                     .links = {{.left  = {.node = "client", .interface = "eth0", .address = "10.0.0.1/30"},
                                .right = {.node = "server", .interface = "eth0", .address = "10.0.0.2/30"}}}},
        .programs = {{.node = "client", .command = {PEER, "client", "10.0.0.2"}},
                     {.node = "server", .command = {PEER, "server"}}},
    };
    constexpr std::size_t client = 0, server = 1;

    const auto now = std::chrono::steady_clock::now();
    co_await runSession(
        std::move(spec), {.workDeadline = now + 20s, .cleanupDeadline = now + 30s},
        [](Session &session) -> awaitable<> {
            co_await session.launch(server);
            EXPECT_EQ((co_await session.receive(server)).payload, "ready");

            co_await session.launch(client);
            session.send(client, {.payload = "ping"});
            EXPECT_EQ((co_await session.receive(client)).payload, "answered");
        });
}
```

The program's position in `programs` identifies it. `launch()` returns once the
process exists, so wait for a message before you rely on it.

A program opens its channel to exchange messages with the test. The messages use
shared memory, never the network under test. This program reports that it is
ready and then waits for a message:

```cpp
#include "gentest/harness_client.h"

int main() {
    using namespace std::chrono_literals;
    auto channel = gentest::harness::Channel::fromEnvironment();

    // Open the application's sockets here.
    channel.send({.payload = "ready"});

    const auto request = channel.receive(std::chrono::steady_clock::now() + 10s);
    return request.payload == "stop" ? 0 : 1;
}
```

`Message::tag` is a number for your own use. The example's
[peer.cpp](../examples/network_harness/peer.cpp) implements both of its programs.

### Change the network

`execute()` runs `ip`, `tc` or `nft` on a node and returns its output:

```cpp
// Lose every packet that the client sends.
(void)co_await session.execute("client", {"tc", "qdisc", "add", "dev", "eth0", "root", "netem", "loss", "100%"});
```

Set `Node::ipv4Forwarding` for a router, and add `routes` and `nats` to the
topology. The [two-gateway NAT setup](../tests/harness/two_nat.h) puts each of
two peers behind its own gateway. [Network model](network_harness_design.md#network-model)
describes bridges, IPv6 and NAT.

### Check how a program ended

`wait()` returns the same [`ProcessResult`](process.md) as `gentest::Process`:

```cpp
session.send(client, {.payload = "stop"});
const auto result = co_await session.wait(client);
EXPECT_TRUE(result.success(), result.standardError.bytes);
```

A program that fails doesn't fail the session, so check every result that
matters. The result keeps the end of each output stream. `inspect()` returns a
snapshot without waiting, and `signal()` sends a signal.

### Handle deadlines

At `workDeadline`, `runSession()` cancels the callback. Cleanup must finish by
`cleanupDeadline`. Give CTest a longer `TIMEOUT`.

If startup, the callback or cleanup fails, or a deadline passes, `runSession()`
throws `SessionRunError` with every cause. A mistake in the `SessionSpec` is a
startup failure too. A skip or a failed assertion in the callback ends the test
as usual, after cleanup. Await `runSession()` directly: a surrounding
`wait_for()` can hide a cleanup failure.

A fixture can own the session instead. Start it with `Session::start()` and
call `stop()` in the teardown hook, because the destructor can't report a
cleanup failure. [Session operations](network_harness_design.md#session-operations)
covers cancellation and the limits of each call.

## Fail a program that stops making progress

Set `Program::watchdog` to fail the session when a program goes silent. `WORKER`
is the path of the program:

```cpp
gentest::harness::Program worker{
    .node     = "worker",
    .command  = {WORKER},
    .watchdog = gentest::WatchdogConfig{.inactivityTimeout = 2s},
};
```

The program links `gentest::notifications_linux` and reports progress on its
own operation:

```cpp
#include "gentest/notification_linux.h"

int main() {
    auto notifications = gentest::notifierFromEnvironment();
    (void)notifications.start("request");

    // Process part of the request, then report it.
    (void)notifications.progress("request processed");
    (void)notifications.finish();
}
```

The watchdog runs from launch, so it also catches a program that never starts
reporting. Await `wait()` or `inspect()` when a program finishes; otherwise its
silence counts as a failure. [Watchdogs](network_harness_design.md#watchdogs) has
the exact rules, and [Notifications and progress watchdogs](notifications.md)
covers the notification API.

## Limits

- Run trusted programs only. Each one keeps your filesystem permissions.
- A session holds up to 16 nodes and 16 programs, and launches each program once.
- Cancellation can't interrupt blocking code in the test.
- The structs gain members in later releases. Initialize them by member name.
- Build the programs and the test with the same gentest version.

[Shared-memory channels](network_harness_design.md#shared-memory-channels) and
[descriptors and resource limits](network_harness_design.md#child-descriptors-output-files-and-resource-limits)
list the remaining limits.

## Use another build system

Only the CMake build provides the harness. Each session starts a helper program,
the supervisor, which builds the network and launches your programs. A test that
doesn't link the CMake target must set its path in `SessionSpec::supervisor`, or
define `GENTEST_HARNESS_SUPERVISOR` as a string. An installation keeps it at
`libexec/gentest/gentest_harness_supervisor`. Set the member too when you run a
cross-compiled test on a machine with another file layout.

## Run a larger network

The [Boost.Asio UDP ring](../examples/udp_ring/) connects 3 to 16 peers. Install
Boost 1.85 or newer, then build it from the gentest source tree. For a vcpkg
build, select the `harness-asio` manifest feature.

```bash
cmake --preset=debug-system \
    -B build/harness \
    -DGENTEST_BUILD_RING_EXAMPLE=ON \
    -DGENTEST_ENABLE_PACKAGE_TESTS=OFF
cmake --build build/harness \
    --target gentest_ring_example
ctest --test-dir build/harness \
    -R '^harness_asio_ring$' \
    --output-on-failure \
    --no-tests=error
```

[How the ring works](network_harness_design.md#the-ring-example) explains what
each peer sends and how the test checks delivery.
