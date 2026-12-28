#pragma once

#include "gentest/process.h"
#include "gentest/temporary_directory.h"
#include "relay.hpp"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <vector>

// Native programs that exchange UDP through the relay.
namespace udp_relay_tests {
inline auto utf8(const std::filesystem::path &path) -> std::string {
    const auto bytes = path.u8string();
    return {bytes.begin(), bytes.end()};
}

// udp_peer creates ROLE.ready once ROLE.port holds its port.
inline auto peerOptions(const std::filesystem::path &work, const std::string &role, std::uint16_t relayPort,
                        const std::vector<std::string> &arguments = {}) -> gentest::ProcessOptions {
    gentest::ProcessOptions options{
        .command   = {UDP_PEER, role, utf8(work), std::to_string(relayPort)},
        .readyFile = work / (role + ".ready"),
    };
    options.command.insert(options.command.end(), arguments.begin(), arguments.end());
    return options;
}

inline auto peerPort(const std::filesystem::path &work, const std::string &role) -> std::uint16_t {
    std::uint16_t port{};
    std::ifstream(work / (role + ".port")) >> port;
    return port;
}

// One line of a peer's own log.
struct Arrival {
    std::int64_t  time{};
    std::uint16_t source{};
    std::string   payload;
};
inline auto arrivals(const std::filesystem::path &work, const std::string &role) -> std::vector<Arrival> {
    std::vector<Arrival> result;
    std::ifstream        log(work / (role + ".log"));
    for (Arrival arrival; log >> arrival.time >> arrival.source >> arrival.payload;) {
        result.push_back(arrival);
    }
    return result;
}

[[gentest::test("process/lossy_exchange")]]
inline void lossyExchange(gentest::TemporaryDirectory &work) {
    // Lose request 2, let request 4 overtake request 3 and delay every reply.
    UdpRelay relay({.drop = {2}, .hold = {{.packet = 3, .behind = 1, .limit = 10s}}}, {.delay = 50ms});

    auto serverOptions     = peerOptions(work.path(), "server", relay.rightPort());
    serverOptions.stopFile = work.path() / "server.stop";
    gentest::Process server(serverOptions);
    gentest::Process client(peerOptions(work.path(), "client", relay.leftPort(), {"4", "3"}));
    ASSERT_TRUE(server.waitReady() && client.waitReady());

    relay.start(peerPort(work.path(), "client"), peerPort(work.path(), "server"));
    EXPECT_TRUE(client.wait().success());
    EXPECT_TRUE(server.stop().success());

    // The server saw the loss and the new order, and only the relay's address.
    const auto requests = arrivals(work.path(), "server");
    ASSERT_EQ(requests.size(), 3U);
    EXPECT_EQ(requests[0].payload, std::string("request-1"));
    EXPECT_EQ(requests[1].payload, std::string("request-4"));
    EXPECT_EQ(requests[2].payload, std::string("request-3"));

    // Each reply reached the client at least 50 ms after its request arrived.
    const auto replies = arrivals(work.path(), "client");
    ASSERT_EQ(replies.size(), 3U);
    for (std::size_t i = 0; i != replies.size(); ++i) {
        EXPECT_EQ(replies[i].payload, "reply-to-" + requests[i].payload);
        EXPECT_EQ(requests[i].source, relay.rightPort());
        EXPECT_EQ(replies[i].source, relay.leftPort());
        EXPECT_TRUE(replies[i].time - requests[i].time >= std::chrono::nanoseconds(50ms).count());
    }

    // The counters attribute the missing request to the policy, not a failure.
    const auto status = relay.stop();
    EXPECT_TRUE(!status.error);
    EXPECT_EQ(status.leftToRight.received, 4U);
    EXPECT_EQ(status.leftToRight.dropped, 1U);
    EXPECT_EQ(status.leftToRight.forwarded, 3U);
    EXPECT_EQ(status.leftToRight.reordered, 1U);
    EXPECT_EQ(status.rightToLeft.received, 3U);
    EXPECT_EQ(status.rightToLeft.forwarded, 3U);
}

[[gentest::test("process/crashed_peer")]]
inline void crashedPeer(gentest::TemporaryDirectory &work) {
    const UdpSocket  left;
    UdpRelay         relay;
    gentest::Process crashing(peerOptions(work.path(), "crashing", relay.rightPort()));
    ASSERT_TRUE(crashing.waitReady());
    const auto port = peerPort(work.path(), "crashing");
    relay.start(left.port(), port);

    // The first datagram ends the program. The relay keeps accepting traffic,
    // and the process result is what reports the crash.
    left.send(relay.leftPort(), "crash");
    const auto &result = crashing.wait();
    EXPECT_TRUE(result.exit == gentest::ProcessExit::exited);
    EXPECT_EQ(result.status, 23UL);
    left.send(relay.leftPort(), "lost");
    ASSERT_TRUE(eventually([&] { return relay.status().leftToRight.forwarded == 2; }));

    const UdpSocket replacement(port);
    replacement.send(relay.rightPort(), "recovered");
    expectDatagram(left, relay.leftPort(), "recovered");
    EXPECT_TRUE(!relay.stop().error);
}

[[gentest::test("process/never_ready")]]
inline void neverReady(gentest::TemporaryDirectory &work) {
    UdpRelay relay;
    auto     options       = peerOptions(work.path(), "silent", relay.rightPort());
    options.startupTimeout = 300ms;
    gentest::Process silent(options);
    EXPECT_FALSE(silent.waitReady());
    EXPECT_TRUE(silent.wait().exit == gentest::ProcessExit::startupTimeout);
    EXPECT_TRUE(silent.wait().cleanupErrors.empty());
}

[[gentest::test("process/forced_stop")]]
inline void forcedStop(gentest::TemporaryDirectory &work) {
    const UdpSocket left;
    UdpRelay        relay;
    auto            options = peerOptions(work.path(), "stubborn", relay.rightPort());
    options.stopFile        = work.path() / "stubborn.stop";
    options.grace           = 100ms;
    gentest::Process stubborn(options);
    ASSERT_TRUE(stubborn.waitReady());
    const auto port = peerPort(work.path(), "stubborn");
    relay.start(left.port(), port);

    EXPECT_TRUE(stubborn.stop().exit == gentest::ProcessExit::forcedStop);
    EXPECT_TRUE(stubborn.wait().cleanupErrors.empty());

    // The killed program loses its port. On Windows its sockets can close just
    // after stop() returns. A surviving program would keep the port for a minute.
    std::optional<UdpSocket> replacement;
    ASSERT_TRUE(eventually([&] {
        try {
            replacement.emplace(port);
        } catch (const std::system_error &) {}
        return replacement.has_value();
    }));

    left.send(relay.leftPort(), "after cleanup");
    expectDatagram(*replacement, relay.rightPort(), "after cleanup");
}
} // namespace udp_relay_tests
