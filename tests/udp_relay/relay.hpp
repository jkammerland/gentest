#pragma once

#include "checks.h"
#include "fault.h"

#include <atomic>
#include <chrono>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>

// The relay with sockets owned by the test. Counters are compared with what
// these sockets sent and received.
namespace udp_relay_tests {
using gentest::UdpRelay;
using gentest::UdpRelayStatus;
using std::chrono::steady_clock;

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

[[gentest::test("relay/wait_until")]]
inline void relayWaitUntil() {
    const UdpSocket left, right;
    UdpRelay        relay({.drop = {1}});
    relay.start(left.port(), right.port());

    const UdpRelay &view    = relay;
    const auto      dropped = [](const UdpRelayStatus &status) { return status.leftToRight.dropped == 1; };
    const auto      timeout = steady_clock::now() + 5ms;
    EXPECT_FALSE(view.waitUntil(timeout, dropped));
    EXPECT_TRUE(steady_clock::now() >= timeout);

    // Send only after the first snapshot, then reenter status() on the next.
    bool       sent     = false;
    const auto deadline = steady_clock::now() + 10s;
    ASSERT_TRUE(view.waitUntil(deadline, [&](const UdpRelayStatus &status) {
        if (!sent) {
            left.send(relay.leftPort(), "drop");
            sent = true;
        }
        return dropped(status) && dropped(view.status());
    }));
    EXPECT_TRUE(steady_clock::now() < deadline);
    EXPECT_TRUE(view.waitUntil(timeout, dropped));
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

[[gentest::test("relay/left_program_moves")]]
inline void relayLeftProgramMoves() {
    const UdpSocket right;
    UdpRelay        relay({.drop = {3}});
    {
        // The first packet arrives before the relay knows either program.
        const UdpSocket left;
        left.send(relay.leftPort(), "one");
        relay.start(right.port());
        expectDatagram(right, relay.rightPort(), "one");
        right.send(relay.rightPort(), "reply one");
        expectDatagram(left, relay.leftPort(), "reply one");
    }

    // A new socket takes over, and packet numbers continue across it.
    const UdpSocket replacement;
    replacement.send(relay.leftPort(), "two");
    replacement.send(relay.leftPort(), "three");
    replacement.send(relay.leftPort(), "four");
    expectDatagram(right, relay.rightPort(), "two");
    expectDatagram(right, relay.rightPort(), "four");
    right.send(relay.rightPort(), "reply two");
    expectDatagram(replacement, relay.leftPort(), "reply two");

    // The right program on the left port is a mistake, not a new left program.
    right.send(relay.leftPort(), "wrong side");
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) { return status.leftToRight.unexpected == 1; }));
    right.send(relay.rightPort(), "reply three");
    expectDatagram(replacement, relay.leftPort(), "reply three");

    const auto status = relay.stop();
    EXPECT_TRUE(status.success());
    EXPECT_EQ(status.leftToRight.received, 4U);
    EXPECT_EQ(status.leftToRight.dropped, 1U);
    EXPECT_EQ(status.rightToLeft.forwarded, 3U);
}

[[gentest::test("relay/left_program_unknown")]]
inline void relayLeftProgramUnknown() {
    const UdpSocket left, right;
    UdpRelay        relay;
    relay.start(right.port());
    right.send(relay.rightPort(), "nobody to send to");
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) { return status.rightToLeft.received == 1; }));
    auto status = relay.status();
    EXPECT_EQ(status.rightToLeft.sendFailed, 1U);
    EXPECT_TRUE(status.rightToLeft.sendError == std::errc::destination_address_required);
    EXPECT_TRUE(!status.error);
    EXPECT_FALSE(status.success());

    left.send(relay.leftPort(), "here");
    expectDatagram(right, relay.rightPort(), "here");
    right.send(relay.rightPort(), "welcome");
    expectDatagram(left, relay.leftPort(), "welcome");
}

[[gentest::test("relay/late_reply")]]
inline void relayLateReply() {
    // Reply 1 answers the original program and waits for reply 2, which answers
    // its replacement. Being late must not give the replacement both.
    const UdpSocket original, replacement, right;
    UdpRelay        relay({}, {.hold = {{.packet = 1, .behind = 1, .limit = 1h}}});
    relay.start(right.port());
    original.send(relay.leftPort(), "original");
    expectDatagram(right, relay.rightPort(), "original");
    right.send(relay.rightPort(), "reply 1");
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) { return status.rightToLeft.queued == 1; }));

    replacement.send(relay.leftPort(), "replacement");
    expectDatagram(right, relay.rightPort(), "replacement");
    right.send(relay.rightPort(), "reply 2");
    expectDatagram(replacement, relay.leftPort(), "reply 2");
    expectDatagram(original, relay.leftPort(), "reply 1");
    EXPECT_TRUE(!replacement.receive(0ms).has_value());
    EXPECT_TRUE(relay.stop().success());
}

[[gentest::test("relay/match_shares_lock")]]
inline void relayMatchSharesLock() {
    // A match often records what it saw, under a lock that the test also uses.
    const UdpSocket  left, right;
    std::mutex       mutex;
    std::atomic<int> calls{};
    UdpRelay         relay({.match = [&](std::string_view) {
        ++calls;
        const std::scoped_lock lock(mutex);
        return true;
    }});
    relay.start(right.port());
    {
        const std::scoped_lock lock(mutex);
        left.send(relay.leftPort(), "x");
        ASSERT_TRUE(eventually([&] { return calls == 1; }));
        EXPECT_EQ(relay.status().leftToRight.received, 0U);
    }
    expectDatagram(right, relay.rightPort(), "x");
}

[[gentest::test("relay/stop_during_match")]]
inline void relayStopDuringMatch() {
    // Packet 2 would release packet 1, but stop() begins while it is matched.
    const UdpSocket   left, right;
    const UdpRelay   *running = nullptr;
    std::atomic<bool> matching{};
    UdpRelay          relay({.match =
                                 [&](std::string_view payload) {
                            if (payload == "second") {
                                matching = true;
                                return running->waitUntil(steady_clock::now() + 10s,
                                                          [](const auto &status) { return status.leftToRight.discarded == 1; });
                            }
                            return true;
                                 },
                             .hold = {{.packet = 1, .behind = 1, .limit = 1h}}});
    running = &relay;
    relay.start(right.port());
    left.send(relay.leftPort(), "first");
    left.send(relay.leftPort(), "second");
    ASSERT_TRUE(eventually([&] { return matching.load(); }));

    // The relay had read both packets, so both need an outcome.
    const auto status = relay.stop();
    EXPECT_EQ(status.leftToRight.received, 2U);
    EXPECT_EQ(status.leftToRight.discarded, 2U);
    EXPECT_TRUE(!right.receive(0ms).has_value());
}

[[gentest::test("relay/endless_sender")]]
inline void relayEndlessSender() {
    // Every packet that the relay reads on the left brings another one.
    const UdpSocket left, right;
    std::uint16_t   leftPort{};
    UdpRelay        relay({.match = [&](std::string_view) {
        left.send(leftPort, "more");
        return true;
    }});
    leftPort = relay.leftPort();
    relay.start(right.port());
    left.send(leftPort, "first");
    ASSERT_TRUE(right.receive(10s).has_value());

    // The other direction still gets its turn, and stop() still returns.
    right.send(relay.rightPort(), "reply");
    expectDatagram(left, leftPort, "reply");
    expectBalanced(relay.stop().leftToRight);
}

[[gentest::test("relay/match_failure")]]
inline void relayMatchFailure() {
    const UdpSocket left, right;
    UdpRelay        relay({.match = [](std::string_view payload) { return payload.at(0) == 'x'; }, .delay = 1h}, {.delay = 1h});
    relay.start(left.port(), right.port());
    left.send(relay.leftPort(), "queued");
    right.send(relay.rightPort(), "queued");
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s,
                                [](const auto &status) { return status.leftToRight.queued == 1 && status.rightToLeft.queued == 1; }));

    // A worker failure ends the wait even if the predicate remains false.
    const auto deadline = steady_clock::now() + 10s;
    left.send(relay.leftPort(), "");
    EXPECT_FALSE(relay.waitUntil(deadline, [](const UdpRelayStatus &status) { return status.leftToRight.forwarded != 0; }));
    EXPECT_TRUE(steady_clock::now() < deadline);
    ASSERT_TRUE(relay.waitUntil(steady_clock::now(), [](const auto &status) { return static_cast<bool>(status.error); }));
    const auto status = relay.stop();
    EXPECT_TRUE(status.error == std::errc::operation_canceled);
    EXPECT_FALSE(status.success());

    // Every packet that was sent is accounted for, including the empty one.
    EXPECT_EQ(status.leftToRight.received, 2U);
    EXPECT_EQ(status.leftToRight.discarded, 2U);
    EXPECT_EQ(status.rightToLeft.received, 1U);
    EXPECT_EQ(status.rightToLeft.discarded, 1U);
}

[[gentest::test("relay/success")]]
inline void relaySuccess() {
    // Losses that the test asked for, or caused by stopping, are no failure.
    gentest::UdpRelayStatus healthy;
    healthy.leftToRight = {.received = 4, .forwarded = 1, .dropped = 1, .discarded = 2, .unexpected = 1};
    healthy.rightToLeft = healthy.leftToRight;
    EXPECT_TRUE(healthy.success());

    auto stopped  = healthy;
    stopped.error = std::make_error_code(std::errc::not_enough_memory);
    EXPECT_FALSE(stopped.success());
    for (const auto direction : {&gentest::UdpRelayStatus::leftToRight, &gentest::UdpRelayStatus::rightToLeft}) {
        for (const auto loss : {&UdpCounters::overflowed, &UdpCounters::sendFailed}) {
            auto lossy             = healthy;
            lossy.*direction.*loss = 1;
            EXPECT_FALSE(lossy.success());
        }
    }
}

[[gentest::test("relay/unexpected_source")]]
inline void relayUnexpectedSource() {
    const UdpSocket left, right, stranger;
    UdpRelay        relay({
        .match =
            [](std::string_view payload) {
                // Throwing here would stop the relay.
                return payload == "stranger" ? throw std::runtime_error("matched a stranger") : true;
            },
        .drop = {1},
    });
    relay.start(left.port(), right.port());

    // The right program is a stranger on the left side too. Neither packet may
    // use up number 1.
    stranger.send(relay.leftPort(), "stranger");
    right.send(relay.leftPort(), "wrong side");
    stranger.send(relay.rightPort(), "stranger");
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) {
        return status.leftToRight.unexpected == 2 && status.rightToLeft.unexpected == 1;
    }));

    left.send(relay.leftPort(), "dropped");
    left.send(relay.leftPort(), "forwarded");
    expectDatagram(right, relay.rightPort(), "forwarded");
    right.send(relay.rightPort(), "reply");
    expectDatagram(left, relay.leftPort(), "reply");

    const auto status = relay.stop();
    EXPECT_EQ(status.leftToRight.received, 2U);
    EXPECT_EQ(status.leftToRight.dropped, 1U);
    EXPECT_EQ(status.leftToRight.forwarded, 1U);
    EXPECT_EQ(status.leftToRight.unexpected, 2U);
    EXPECT_EQ(status.rightToLeft.received, 1U);
    EXPECT_EQ(status.rightToLeft.unexpected, 1U);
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
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s,
                                [](const auto &status) { return status.leftToRight.received == 10 && status.rightToLeft.queued == 1; }));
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
    // Don't sleep between checks, since a coarse timer can outlast the delay.
    std::uint64_t discarded = 0;
    for (int round = 0; round != 10; ++round) {
        const UdpSocket left, right;
        UdpRelay        relay({.delay = 8ms});
        relay.start(left.port(), right.port());
        left.send(relay.leftPort(), "x");

        const auto deadline = steady_clock::now() + 10s;
        while (relay.status().leftToRight.received == 0 && steady_clock::now() < deadline) {
            std::this_thread::yield();
        }

        const auto stopped = relay.stop().leftToRight;
        ASSERT_EQ(stopped.received, 1U);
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
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s,
                                [](const auto &status) { return status.leftToRight.queued == 1 && status.rightToLeft.queued == 1; }));

    breakReceive(relay.rightPort());
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) { return static_cast<bool>(status.error); }));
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
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) { return status.leftToRight.received == 1; }));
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
    ASSERT_TRUE(relay.waitUntil(steady_clock::now() + 10s, [](const auto &status) { return status.leftToRight.forwarded == 3; }));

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
    EXPECT_THROW(relay.start(0), std::invalid_argument);
    EXPECT_THROW(relay.start(relay.leftPort()), std::invalid_argument);
    relay.start(left.port(), right.port());
    EXPECT_THROW(relay.start(left.port(), right.port()), std::logic_error);
    EXPECT_THROW(relay.start(right.port()), std::logic_error);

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
