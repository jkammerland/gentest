#pragma once

#include "gentest/harness.h"
#include "gentest/test.h"

#include <chrono>
#include <string>

namespace network {

using namespace gentest;
using namespace gentest::asserts;
using namespace gentest::harness;
using namespace std::chrono_literals;

[[gentest::test]]
inline auto recovers_from_outage() -> awaitable<> {
    // Give the client and the server their own network stacks, joined by one link.
    SessionSpec spec{
        .topology = {.nodes = {{.name = "client"}, {.name = "server"}},
                     .links = {{.left  = {.node = "client", .interface = "eth0", .address = "10.0.0.1/30"},
                                .right = {.node = "server", .interface = "eth0", .address = "10.0.0.2/30"}}}},
        // CMake sets PEER to the path of the example's udp_peer executable.
        .programs = {{.node = "client", .command = {PEER, "client", "10.0.0.2"}}, {.node = "server", .command = {PEER, "server"}}},
    };
    constexpr std::size_t client = 0, server = 1;

    const auto now = std::chrono::steady_clock::now();
    co_await runSession(std::move(spec), {.workDeadline = now + 20s, .cleanupDeadline = now + 30s}, [](Session &session) -> awaitable<> {
        // launch() returns once the process exists. Wait until the server has its port.
        co_await session.launch(server);
        EXPECT_EQ((co_await session.receive(server)).payload, "ready");
        co_await session.launch(client);

        session.send(client, {.payload = "ping"});
        EXPECT_EQ((co_await session.receive(client)).payload, "answered");

        // Lose every packet on the link. Messages to the programs still arrive.
        (void)co_await session.execute("client", {"tc", "qdisc", "add", "dev", "eth0", "root", "netem", "loss", "100%"});
        session.send(client, {.payload = "ping"});
        EXPECT_EQ((co_await session.receive(client)).payload, "no answer");

        (void)co_await session.execute("client", {"tc", "qdisc", "del", "dev", "eth0", "root"});
        session.send(client, {.payload = "ping"});
        EXPECT_EQ((co_await session.receive(client)).payload, "answered");

        session.send(client, {.payload = "quit"});
        const auto result = co_await session.wait(client);
        EXPECT_TRUE(result.success(), result.standardError.bytes);
    });
}

} // namespace network
