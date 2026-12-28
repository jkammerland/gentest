#pragma once

#include "fault.h"
#include "gentest/test.h"
#include "gentest/udp_relay.h"

#include <chrono>
#include <concepts>
#include <stdexcept>
#include <string>
#include <thread>

// The relay with sockets owned by the test. Counters are compared with what
// these sockets sent and received.
namespace udp_relay_tests {
using namespace gentest::asserts;
using gentest::UdpCounters;
using gentest::UdpRelay;
using namespace std::chrono_literals;

inline auto eventually(const std::predicate auto &condition) -> bool {
    const auto deadline = std::chrono::steady_clock::now() + 10s;
    while (!condition()) {
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(1ms);
    }
    return true;
}

// Every received datagram must be accounted for exactly once.
inline void expectBalanced(const UdpCounters &counters) {
    EXPECT_EQ(counters.received,
              counters.forwarded + counters.dropped + counters.overflowed + counters.sendFailed + counters.discarded + counters.queued);
}

inline void expectDatagram(const UdpSocket &socket, std::uint16_t source, const std::string &payload) {
    const auto datagram = socket.receive(10s);
    ASSERT_TRUE(datagram.has_value(), "datagram did not arrive");
    EXPECT_EQ(datagram->source, source);
    EXPECT_TRUE(datagram->payload == payload, "payload changed in transit");
}

[[gentest::test("relay/bidirectional")]]
inline void relayBidirectional() {
    const UdpSocket left, right;
    UdpRelay        relay;
    relay.start(left.port(), right.port());

    // Empty and maximum-size datagrams must cross unchanged.
    const std::string largest(65507, 'x');
    for (const auto &payload : {std::string("request"), std::string(), largest}) {
        left.send(relay.leftPort(), payload);
        expectDatagram(right, relay.rightPort(), payload);
    }
    right.send(relay.rightPort(), "reply");
    expectDatagram(left, relay.leftPort(), "reply");

    // A datagram that a peer has received is already counted.
    const auto status = relay.status();
    EXPECT_EQ(status.leftToRight.received, 3U);
    EXPECT_EQ(status.leftToRight.forwarded, 3U);
    EXPECT_EQ(status.rightToLeft.received, 1U);
    EXPECT_EQ(status.rightToLeft.forwarded, 1U);
    EXPECT_TRUE(!status.error);
}

[[gentest::test("relay/before_start")]]
inline void relayBeforeStart() {
    const UdpSocket left, right;
    UdpRelay        relay;
    left.send(relay.leftPort(), "early");
    EXPECT_EQ(relay.status().leftToRight.received, 0U);

    relay.start(left.port(), right.port());
    expectDatagram(right, relay.rightPort(), "early");
}

[[gentest::test("relay/unexpected_source")]]
inline void relayUnexpectedSource() {
    const UdpSocket left, right, stranger;
    UdpRelay        relay({.drop = {1}});
    relay.start(left.port(), right.port());

    // The right peer is a stranger on the left side too. Neither datagram may
    // use up packet number 1.
    stranger.send(relay.leftPort(), "stranger");
    right.send(relay.leftPort(), "wrong side");
    ASSERT_TRUE(eventually([&] { return relay.status().leftToRight.unexpected == 2; }));

    left.send(relay.leftPort(), "dropped");
    left.send(relay.leftPort(), "forwarded");
    expectDatagram(right, relay.rightPort(), "forwarded");

    const auto status = relay.stop();
    EXPECT_EQ(status.leftToRight.received, 2U);
    EXPECT_EQ(status.leftToRight.dropped, 1U);
    EXPECT_EQ(status.leftToRight.forwarded, 1U);
    EXPECT_EQ(status.leftToRight.unexpected, 2U);
    EXPECT_EQ(status.rightToLeft.unexpected, 0U);
}

[[gentest::test("relay/overflow_and_stop")]]
inline void relayOverflowAndStop() {
    const UdpSocket left, right;
    UdpRelay        relay({.delay = 1h, .queueLimit = 4}, {.delay = 1h});
    relay.start(left.port(), right.port());
    right.send(relay.rightPort(), "reply");
    for (int i = 0; i != 10; ++i) {
        left.send(relay.leftPort(), "x");
    }
    ASSERT_TRUE(eventually([&] {
        const auto status = relay.status();
        return status.leftToRight.received == 10 && status.rightToLeft.queued == 1;
    }));
    const auto running = relay.status();
    EXPECT_EQ(running.leftToRight.queued, 4U);
    EXPECT_EQ(running.leftToRight.overflowed, 6U);

    // Stopping neither waits for the hour nor delivers what is queued.
    const auto stopped = relay.stop();
    EXPECT_EQ(stopped.leftToRight.discarded, 4U);
    EXPECT_EQ(stopped.leftToRight.queued, 0U);
    EXPECT_EQ(stopped.leftToRight.forwarded, 0U);
    expectBalanced(stopped.leftToRight);
    EXPECT_EQ(stopped.rightToLeft.discarded, 1U);
    EXPECT_EQ(stopped.rightToLeft.queued, 0U);
    EXPECT_TRUE(!right.receive(50ms).has_value());
}

[[gentest::test("relay/stop_before_due")]]
inline void relayStopBeforeDue() {
    // The packet becomes due while the relay's thread waits, just after stop()
    // was called. On a busy machine it can also leave just before the call, so
    // require a discard in one of the rounds and consistent results in all.
    std::uint64_t discarded = 0;
    for (int round = 0; round != 10; ++round) {
        const UdpSocket left, right;
        UdpRelay        relay({.delay = 8ms});
        relay.start(left.port(), right.port());
        left.send(relay.leftPort(), "x");
        ASSERT_TRUE(eventually([&] { return relay.status().leftToRight.received == 1; }));

        const auto stopped = relay.stop().leftToRight;
        expectBalanced(stopped);
        EXPECT_EQ(right.receive(0ms).has_value(), stopped.forwarded == 1);
        discarded += stopped.discarded;
    }
    EXPECT_TRUE(discarded != 0, "stop() sent every packet that was still waiting");
}

[[gentest::test("relay/receive_failure")]]
inline void relayReceiveFailure() {
    const UdpSocket left, right;
    UdpRelay        relay({.delay = 1h}, {.delay = 1h});
    relay.start(left.port(), right.port());
    left.send(relay.leftPort(), "queued");
    right.send(relay.rightPort(), "queued");
    ASSERT_TRUE(eventually([&] {
        const auto status = relay.status();
        return status.leftToRight.queued == 1 && status.rightToLeft.queued == 1;
    }));

    breakReceive(relay.rightPort());
    ASSERT_TRUE(eventually([&] { return static_cast<bool>(relay.status().error); }));
    const auto failed = relay.status();
#ifdef _WIN32
    EXPECT_EQ(failed.error.value(), WSAESHUTDOWN);
#else
    EXPECT_EQ(failed.error.value(), ENOTSOCK);
#endif
    for (const auto &counters : {failed.leftToRight, failed.rightToLeft}) {
        EXPECT_EQ(counters.discarded, 1U);
        EXPECT_EQ(counters.queued, 0U);
    }

    // The failure and its counters survive an explicit stop.
    const auto stopped = relay.stop();
    EXPECT_TRUE(stopped.error == failed.error);
    EXPECT_EQ(stopped.leftToRight.discarded, 1U);
}

[[gentest::test("relay/send_failure")]]
inline void relaySendFailure() {
    const UdpSocket left, right;
    UdpRelay        relay;
    breakSend(relay.rightPort());
    relay.start(left.port(), right.port());

    left.send(relay.leftPort(), "cannot be sent");
    ASSERT_TRUE(eventually([&] { return relay.status().leftToRight.received == 1; }));
    const auto status = relay.status();
    EXPECT_EQ(status.leftToRight.sendFailed, 1U);
    EXPECT_EQ(status.leftToRight.forwarded, 0U);
    EXPECT_TRUE(static_cast<bool>(status.leftToRight.sendError));

    // One failed send neither stops the relay nor affects the other direction.
    EXPECT_TRUE(!status.error);
    right.send(relay.rightPort(), "still running");
    expectDatagram(left, relay.leftPort(), "still running");
}

[[gentest::test("relay/closed_peer")]]
inline void relayClosedPeer() {
    // Open every other socket first, so none of them can take the freed port.
    const UdpSocket left;
    UdpRelay        relay;
#ifdef _WIN32
    const UdpSocket control;
#endif
    std::uint16_t closed{};
    {
        const UdpSocket right;
        closed = right.port();
    }

#ifdef _WIN32
    // Without the relay's socket options, Windows fails the next receive after
    // a datagram to a closed port. Prove that this host produces that error.
    control.send(closed, "nobody listens");
    int error = 0;
    try {
        (void)control.receive(10s);
    } catch (const std::system_error &failure) { error = failure.code().value(); }
    ASSERT_EQ(error, WSAECONNRESET);
#endif

    relay.start(left.port(), closed);
    for (int i = 0; i != 3; ++i) {
        left.send(relay.leftPort(), "nobody listens");
    }
    ASSERT_TRUE(eventually([&] { return relay.status().leftToRight.forwarded == 3; }));

    // A new program on the same port can still talk through the relay.
    const UdpSocket right(closed);
    right.send(relay.rightPort(), "back again");
    expectDatagram(left, relay.leftPort(), "back again");
    const auto status = relay.stop();
    EXPECT_TRUE(!status.error);
    EXPECT_EQ(status.leftToRight.sendFailed, 0U);
    expectBalanced(status.leftToRight);
}

[[gentest::test("relay/lifecycle")]]
inline void relayLifecycle() {
    const UdpSocket left, right;
    UdpRelay        relay;
    const auto      leftPort = relay.leftPort(), rightPort = relay.rightPort();
    EXPECT_TRUE(leftPort != 0 && rightPort != 0 && leftPort != rightPort);
    EXPECT_FALSE(inheritedByChildren(relay.leftPort()));
    EXPECT_FALSE(inheritedByChildren(relay.rightPort()));

    EXPECT_THROW(relay.start(0, right.port()), std::invalid_argument);
    EXPECT_THROW(relay.start(left.port(), relay.rightPort()), std::invalid_argument);
    relay.start(left.port(), right.port());
    EXPECT_THROW(relay.start(left.port(), right.port()), std::logic_error);

    (void)relay.stop();
    (void)relay.stop();
    EXPECT_THROW(relay.start(left.port(), right.port()), std::logic_error);
    const UdpSocket reusedLeft(leftPort), reusedRight(rightPort);
    EXPECT_EQ(reusedLeft.port(), leftPort);
    EXPECT_EQ(reusedRight.port(), rightPort);

    // A relay that never starts still closes cleanly.
    UdpRelay unused;
    EXPECT_EQ(unused.stop().leftToRight.received, 0U);
}
} // namespace udp_relay_tests
