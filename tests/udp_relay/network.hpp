#pragma once

#include "checks.h"
#include "fault.h"

#include <array>
#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <stdexcept>
#include <string>
#include <string_view>

namespace udp_relay_tests {
using gentest::UdpNetwork;

[[gentest::test("network/ring")]]
inline void networkRing() {
    constexpr std::size_t            count = 16;
    std::array<UdpSocket, count>     peers;
    std::array<std::uint16_t, count> ports{};
    UdpNetwork                       network;
    for (std::size_t i = 0; i != count; ++i) {
        ports[i] = network.addPeer(peers[i].port());
    }

    // Every proxy already accepts datagrams before start().
    for (std::size_t i = 0; i != count; ++i) {
        const auto next = (i + 1) % count;
        network.addLink(ports[i], ports[next]);
        peers[i].send(ports[next], std::to_string(i));
    }

    network.start();
    for (std::size_t i = 0; i != count; ++i) {
        expectDatagram(peers[(i + 1) % count], ports[i], std::to_string(i));
    }

    const auto status = network.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.unexpected, 0U);
    EXPECT_EQ(status.links.size(), count);
    for (std::size_t i = 0; i != count; ++i) {
        const auto counters = status.link(ports[i], ports[(i + 1) % count]);
        EXPECT_EQ(counters.received, 1U);
        EXPECT_EQ(counters.forwarded, 1U);
        expectBalanced(counters);
    }
}

[[gentest::test("network/blocked_reply")]]
inline void networkBlockedReply() {
    const UdpSocket client, server, observer;
    UdpNetwork      network;
    const auto      a = network.addPeer(client.port()), b = network.addPeer(server.port()), c = network.addPeer(observer.port());
    network.addLink(a, b);
    network.addLink(b, a);
    network.addLink(b, c);
    network.addLink(c, a);
    network.setBlocked(b, a, true);
    network.start();

    // The server can address the client using only the source of its request.
    client.send(b, "request");
    const auto request = server.receive(10s);
    ASSERT_TRUE(request.has_value());
    ASSERT_EQ(request->source, a);
    EXPECT_EQ(request->payload, std::string("request"));
    server.send(request->source, "blocked");
    ASSERT_TRUE(eventually([&] { return network.status().link(b, a).dropped == 1; }));

    // Other links with the same sender or receiver still work.
    server.send(c, "report");
    expectDatagram(observer, b, "report");
    observer.send(a, "notice");
    expectDatagram(client, c, "notice");
    const auto partition = network.status();
    ASSERT_EQ(partition.links.size(), 4U);
    for (const auto &link : partition.links) {
        EXPECT_EQ(link.blocked, link.from == b && link.to == a);
    }

    network.setBlocked(b, a, false);
    server.send(request->source, "recovered");
    expectDatagram(client, b, "recovered");
    const auto status = network.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.link(b, a).received, 2U);
    EXPECT_EQ(status.link(b, a).forwarded, 1U);
    EXPECT_EQ(status.link(b, a).dropped, 1U);
    for (const auto &link : status.links) {
        EXPECT_FALSE(link.blocked);
        expectBalanced(link.counters);
    }
}

[[gentest::test("network/partition_and_recovery")]]
inline void networkPartitionAndRecovery() {
    const UdpSocket first, second, sink;
    unsigned        matches = 0;
    UdpNetwork      network;
    const auto      a = network.addPeer(first.port()), b = network.addPeer(second.port()), c = network.addPeer(sink.port());
    const auto      match = [&](std::string_view) {
        ++matches;
        return true;
    };
    network.addLink(a, c, {.match = match, .drop = {2}, .hold = {{.packet = 1, .limit = 1h}}});
    network.addLink(b, c, {.hold = {{.packet = 1, .limit = 1h}}});
    network.start();

    // Blocking a single link drains only its queue.
    first.send(c, "held from A");
    second.send(c, "held from B");
    ASSERT_TRUE(eventually([&] {
        const auto status = network.status();
        return status.link(a, c).queued == 1 && status.link(b, c).queued == 1;
    }));
    network.setBlocked(a, c, true);
    const auto partition = network.status();
    EXPECT_EQ(partition.link(a, c).queued, 0U);
    EXPECT_EQ(partition.link(a, c).dropped, 1U);
    EXPECT_EQ(partition.link(b, c).queued, 1U);

    first.send(c, "blocked");
    ASSERT_TRUE(eventually([&] { return network.status().link(a, c).dropped == 2; }));
    second.send(c, "overtaking");
    expectDatagram(sink, b, "overtaking");
    expectDatagram(sink, b, "held from B");

    // The blocked packet never reached match, so the first packet back is #2.
    network.setBlocked(a, c, false);
    first.send(c, "policy drop");
    first.send(c, "delivered");
    expectDatagram(sink, a, "delivered");

    const auto status = network.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(matches, 3U);
    EXPECT_EQ(status.link(a, c).received, 4U);
    EXPECT_EQ(status.link(a, c).dropped, 3U);
    EXPECT_EQ(status.link(a, c).forwarded, 1U);
    EXPECT_EQ(status.link(b, c).forwarded, 2U);
    EXPECT_EQ(status.link(b, c).reordered, 1U);
    expectBalanced(status.link(a, c));
    expectBalanced(status.link(b, c));
    EXPECT_FALSE(sink.receive(0ms).has_value());
}

[[gentest::test("network/partition_during_match")]]
inline void networkPartitionDuringMatch() {
    const UdpSocket   first, second;
    std::mutex        mutex;
    std::atomic<bool> matching{};
    UdpNetwork        network;
    const auto        a = network.addPeer(first.port()), b = network.addPeer(second.port());
    const auto        match = [&](std::string_view) {
        matching = true;
        const std::scoped_lock lock(mutex);
        return true;
    };
    network.addLink(a, b, {.match = match, .drop = {1}});
    network.start();

    // The entire partition passes while the worker is inside match.
    {
        const std::scoped_lock lock(mutex);
        first.send(b, "in flight");
        ASSERT_TRUE(eventually([&] { return matching.load(); }));
        network.setBlocked(a, b, true);
        network.setBlocked(a, b, false);
    }

    // The interrupted match must not consume packet number 1.
    first.send(b, "policy drop");
    first.send(b, "after recovery");
    expectDatagram(second, a, "after recovery");
    const auto status = network.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.link(a, b).dropped, 2U);
    EXPECT_EQ(status.link(a, b).forwarded, 1U);
    expectBalanced(status.link(a, b));
}

[[gentest::test("network/stop_after_block")]]
inline void networkStopAfterBlock() {
    const UdpSocket   first, second;
    std::atomic<bool> matching{};
    std::atomic<bool> sawStop{};
    UdpNetwork        network;
    const auto        a = network.addPeer(first.port()), b = network.addPeer(second.port());

    // A discard in the reverse direction proves stop() began during match.
    network.addLink(b, a, {.delay = 1h});
    network.addLink(a, b, {.match = [&](std::string_view) {
                        matching = true;
                        sawStop  = eventually([&] { return network.status().link(b, a).discarded == 1; });
                        return true;
                    }});
    network.start();
    second.send(a, "queued");
    ASSERT_TRUE(eventually([&] { return network.status().link(b, a).queued == 1; }));

    first.send(b, "in flight");
    ASSERT_TRUE(eventually([&] { return matching.load(); }));
    network.setBlocked(a, b, true);
    const auto status = network.stop();
    EXPECT_TRUE(sawStop.load());
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.link(a, b).dropped, 1U);
    EXPECT_EQ(status.link(a, b).discarded, 0U);
    EXPECT_EQ(status.link(b, a).discarded, 1U);
    expectBalanced(status.link(a, b));
}

[[gentest::test("network/overflow")]]
inline void networkOverflow() {
    const UdpSocket first, second;
    UdpNetwork      network;
    const auto      a = network.addPeer(first.port()), b = network.addPeer(second.port());
    network.addLink(a, b, {.delay = 5ms});
    network.addLink(b, a, {.delay = 1h, .queueLimit = 1});
    network.start();

    // A full queue in one direction must not prevent a timed release in the other.
    second.send(a, "queued");
    second.send(a, "overflow");
    ASSERT_TRUE(eventually([&] { return network.status().link(b, a).overflowed == 1; }));
    const auto sent = std::chrono::steady_clock::now();
    first.send(b, "delayed");
    expectDatagram(second, a, "delayed");
    EXPECT_TRUE(std::chrono::steady_clock::now() - sent >= 5ms);

    const auto status = network.stop();
    EXPECT_FALSE(status.success());
    EXPECT_TRUE(!status.error);
    EXPECT_EQ(status.link(a, b).forwarded, 1U);
    EXPECT_EQ(status.link(b, a).received, 2U);
    EXPECT_EQ(status.link(b, a).overflowed, 1U);
    EXPECT_EQ(status.link(b, a).discarded, 1U);
    expectBalanced(status.link(b, a));
    EXPECT_FALSE(first.receive(0ms).has_value());
}

[[gentest::test("network/unexpected")]]
inline void networkUnexpected() {
    const UdpSocket first, second, third, stranger;
    UdpNetwork      network;
    const auto      a = network.addPeer(first.port()), b = network.addPeer(second.port()), c = network.addPeer(third.port());
    const auto      match = [](std::string_view payload) {
        if (payload != "first" && payload != "second") {
            throw std::runtime_error("matched an unexpected sender");
        }
        return true;
    };
    network.addLink(a, b, {.match = match, .drop = {1}});
    network.addLink(b, c);
    network.start();

    // An unknown source, two missing directions and a self-send.
    stranger.send(b, "unknown");
    second.send(a, "no reverse");
    third.send(b, "no reverse");
    first.send(a, "self");
    ASSERT_TRUE(eventually([&] { return network.status().unexpected == 4; }));

    first.send(b, "first");
    first.send(b, "second");
    expectDatagram(second, a, "second");
    const auto status = network.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.link(a, b).received, 2U);
    EXPECT_EQ(status.link(a, b).dropped, 1U);
    EXPECT_EQ(status.link(a, b).forwarded, 1U);
    EXPECT_EQ(status.link(b, c).received, 0U);
    EXPECT_FALSE(first.receive(0ms).has_value());
    EXPECT_FALSE(third.receive(0ms).has_value());
}

[[gentest::test("network/send_failure")]]
inline void networkSendFailure() {
    const UdpSocket first, second;
    UdpNetwork      network;
    const auto      a = network.addPeer(first.port()), b = network.addPeer(second.port());
    network.addLink(a, b);
    network.addLink(b, a);
    breakSend(a);
    network.start();

    first.send(b, "cannot be sent");
    ASSERT_TRUE(eventually([&] { return network.status().link(a, b).sendFailed == 1; }));

    // The failed send on A's proxy must leave its receive side usable.
    second.send(a, "still running");
    expectDatagram(first, b, "still running");
    const auto status = network.stop();
    EXPECT_FALSE(status.success());
    EXPECT_TRUE(!status.error);
    EXPECT_TRUE(static_cast<bool>(status.link(a, b).sendError));
    EXPECT_EQ(status.link(a, b).forwarded, 0U);
    EXPECT_EQ(status.link(b, a).forwarded, 1U);
    expectBalanced(status.link(a, b));
}

[[gentest::test("network/match_failure")]]
inline void networkMatchFailure() {
    const UdpSocket first, second, third;
    UdpNetwork      network;
    const auto      a = network.addPeer(first.port()), b = network.addPeer(second.port()), c = network.addPeer(third.port());
    network.addLink(a, b, {.delay = 1h});
    network.addLink(b, c, {.match = [](std::string_view payload) { return payload.at(0) == 'x'; }});
    network.start();
    first.send(b, "queued");
    ASSERT_TRUE(eventually([&] { return network.status().link(a, b).queued == 1; }));

    // A throwing match stops all links, including the one with queued traffic.
    second.send(c, "");
    ASSERT_TRUE(eventually([&] { return static_cast<bool>(network.status().error); }));
    const auto status = network.stop();
    EXPECT_FALSE(status.success());
    EXPECT_TRUE(status.error == std::errc::operation_canceled);
    for (const auto &counters : {status.link(a, b), status.link(b, c)}) {
        EXPECT_EQ(counters.received, 1U);
        EXPECT_EQ(counters.discarded, 1U);
        expectBalanced(counters);
    }
}

[[gentest::test("network/lifecycle")]]
inline void networkLifecycle() {
    const UdpSocket first, second, third;
    UdpNetwork      network;
    EXPECT_THROW((void)network.addPeer(0), std::invalid_argument);
    const auto a = network.addPeer(first.port()), b = network.addPeer(second.port());
    EXPECT_FALSE(inheritedByChildren(a));
    EXPECT_FALSE(inheritedByChildren(b));
    EXPECT_THROW((void)network.addPeer(first.port()), std::invalid_argument);
    EXPECT_THROW((void)network.addPeer(a), std::invalid_argument);

    EXPECT_THROW(network.addLink(a, a), std::invalid_argument);
    EXPECT_THROW(network.addLink(first.port(), b), std::invalid_argument);
    EXPECT_THROW(network.addLink(a, second.port()), std::invalid_argument);
    EXPECT_THROW(network.addLink(a, b, {.drop = {0}}), std::invalid_argument);
    EXPECT_THROW(network.start(), std::logic_error);

    network.addLink(a, b);
    EXPECT_THROW(network.addLink(a, b), std::invalid_argument);
    EXPECT_THROW(network.setBlocked(b, a, true), std::invalid_argument);
    EXPECT_THROW((void)network.status().link(b, a), std::invalid_argument);
    network.start();
    EXPECT_THROW(network.start(), std::logic_error);
    EXPECT_THROW((void)network.addPeer(third.port()), std::logic_error);
    EXPECT_THROW(network.addLink(b, a), std::logic_error);

    first.send(b, "one");
    expectDatagram(second, a, "one");
    const auto stopped = network.stop();
    EXPECT_EQ(stopped.link(a, b).received, 1U);
    EXPECT_EQ(network.stop().link(a, b).received, 1U);
    EXPECT_THROW(network.start(), std::logic_error);
    EXPECT_THROW(network.setBlocked(a, b, true), std::logic_error);
    const UdpSocket reusedA(a), reusedB(b);
    EXPECT_EQ(reusedA.port(), a);
    EXPECT_EQ(reusedB.port(), b);
}
} // namespace udp_relay_tests
