#pragma once

#include "gentest/test.h"
#include "udp_lane.h"

#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Scheduling and accounting with explicit times. Nothing here reads a clock.
namespace udp_relay_tests {
using namespace gentest::asserts;
using gentest::UdpPolicy;
namespace detail = gentest::detail;
using namespace std::chrono_literals;

struct LaneRun {
    detail::UdpLane          lane;
    std::vector<std::string> sent;
    std::error_code          result;

    explicit LaneRun(UdpPolicy policy) : lane(std::move(policy)) {}

    static auto at(std::chrono::nanoseconds offset) -> detail::UdpLane::Time {
        return detail::UdpLane::Time(std::chrono::duration_cast<detail::UdpLane::Time::duration>(1h + offset));
    }
    auto send() -> detail::UdpLane::Send {
        return [this](std::string_view payload) {
            sent.emplace_back(payload);
            return result;
        };
    }
    void arrive(std::string_view payload, std::chrono::nanoseconds time) {
        const auto rules = lane.rules();
        lane.arrive(*rules, payload, !rules->match || rules->match(payload), at(time), send());
    }
    void release(std::chrono::nanoseconds time) { lane.release(at(time)); }
};

using Payloads = std::vector<std::string>;

[[gentest::test("lane/drop")]]
inline void laneDrop() {
    LaneRun run({.drop = {2, 4}});
    for (const char *payload : {"1", "2", "3", "4", "5"}) {
        run.arrive(payload, 0ms);
    }

    EXPECT_EQ(run.sent, (Payloads{"1", "3", "5"}));
    const auto counters = run.lane.counters();
    EXPECT_EQ(counters.received, 5U);
    EXPECT_EQ(counters.forwarded, 3U);
    EXPECT_EQ(counters.dropped, 2U);
    EXPECT_EQ(counters.queued, 0U);
}

[[gentest::test("lane/delay")]]
inline void laneDelay() {
    LaneRun run({.delay = 20ms});
    EXPECT_TRUE(!run.lane.next());
    run.arrive("1", 0ms);
    run.arrive("2", 5ms);
    ASSERT_TRUE(run.lane.next() == LaneRun::at(20ms));

    run.release(20ms - 1ns);
    EXPECT_TRUE(run.sent.empty());
    EXPECT_EQ(run.lane.counters().queued, 2U);

    run.release(20ms);
    EXPECT_EQ(run.sent, (Payloads{"1"}));
    ASSERT_TRUE(run.lane.next() == LaneRun::at(25ms));
    run.release(25ms);
    EXPECT_EQ(run.sent, (Payloads{"1", "2"}));
    EXPECT_TRUE(!run.lane.next());
    EXPECT_EQ(run.lane.counters().forwarded, 2U);
}

[[gentest::test("lane/reorder")]]
inline void laneReorder() {
    LaneRun run({.hold = {{.packet = 2, .behind = 2}}});
    for (const char *payload : {"1", "2", "3"}) {
        run.arrive(payload, 0ms);
    }
    EXPECT_EQ(run.sent, (Payloads{"1", "3"}));
    EXPECT_EQ(run.lane.counters().reordered, 0U);

    run.arrive("4", 1ms);
    run.arrive("5", 2ms);
    EXPECT_EQ(run.sent, (Payloads{"1", "3", "4", "2", "5"}));
    EXPECT_EQ(run.lane.counters().reordered, 1U);
    EXPECT_EQ(run.lane.counters().holdsExpired, 0U);
}

[[gentest::test("lane/combined_faults")]]
inline void laneCombinedFaults() {
    // Neither the earlier datagram 1 nor the dropped datagram 3 overtakes 2.
    LaneRun run({.drop = {3}, .delay = 5ms, .hold = {{.packet = 2, .behind = 1}}});
    run.arrive("1", 0ms);
    run.arrive("2", 0ms);
    run.arrive("3", 1ms);
    run.arrive("4", 1ms);
    for (auto time = 1ms; time <= 10ms; ++time) {
        run.release(time);
    }

    EXPECT_EQ(run.sent, (Payloads{"1", "4", "2"}));
    EXPECT_EQ(run.lane.counters().dropped, 1U);
    EXPECT_EQ(run.lane.counters().reordered, 1U);
}

[[gentest::test("lane/policy_change")]]
inline void lanePolicyChange() {
    LaneRun run({.delay = 20ms, .hold = {{.packet = 1}}});
    run.arrive("old hold", 0ms);
    run.arrive("old delayed", 0ms);

    // New packet 1 can overtake old packet 1, but the original delay remains.
    auto rules = std::make_shared<detail::UdpLane::Rules>(UdpPolicy{.hold = {{.packet = 2}}});
    run.lane.swapRules(rules);
    run.arrive("fast", 1ms);
    run.arrive("new hold", 2ms);
    ASSERT_TRUE(run.lane.next() == LaneRun::at(20ms));
    run.release(20ms - 1ns);
    EXPECT_EQ(run.sent, (Payloads{"fast"}));

    // The two older packets leave together in arrival order. Neither can
    // release a newer hold, independent of their policy numbers.
    run.release(20ms);
    EXPECT_EQ(run.sent, (Payloads{"fast", "old hold", "old delayed"}));
    EXPECT_EQ(run.lane.counters().queued, 1U);
    run.arrive("last", 21ms);
    EXPECT_EQ(run.sent, (Payloads{"fast", "old hold", "old delayed", "last", "new hold"}));
    EXPECT_EQ(run.lane.counters().reordered, 2U);
    EXPECT_EQ(run.lane.counters().holdsExpired, 0U);
}

[[gentest::test("lane/hold_limit")]]
inline void laneHoldLimit() {
    LaneRun run({.delay = 5ms, .hold = {{.packet = 1, .behind = 2, .limit = 10ms}}});
    run.arrive("1", 0ms);
    run.arrive("2", 1ms);
    run.release(6ms);
    EXPECT_EQ(run.sent, (Payloads{"2"}));

    // The limit starts when the datagram is due, not when it arrives.
    ASSERT_TRUE(run.lane.next() == LaneRun::at(15ms));
    run.release(15ms - 1ns);
    EXPECT_EQ(run.sent, (Payloads{"2"}));
    run.release(15ms);
    EXPECT_EQ(run.sent, (Payloads{"2", "1"}));
    EXPECT_EQ(run.lane.counters().holdsExpired, 1U);
    EXPECT_EQ(run.lane.counters().reordered, 0U);
}

[[gentest::test("lane/overlapping_holds")]]
inline void laneOverlappingHolds() {
    // Releasing a held datagram counts as overtaking an earlier held one.
    LaneRun run({.hold = {{.packet = 1, .behind = 2}, {.packet = 2, .behind = 1}}});
    for (const char *payload : {"1", "2", "3", "4"}) {
        run.arrive(payload, 0ms);
    }
    EXPECT_EQ(run.sent, (Payloads{"3", "2", "1", "4"}));
    EXPECT_EQ(run.lane.counters().reordered, 2U);

    // Holds that complete together leave in arrival order.
    LaneRun together({.hold = {{.packet = 1, .behind = 1}, {.packet = 2, .behind = 1}}});
    for (const char *payload : {"1", "2", "3"}) {
        together.arrive(payload, 0ms);
    }
    EXPECT_EQ(together.sent, (Payloads{"3", "1", "2"}));
}

[[gentest::test("lane/late_wakeup")]]
inline void laneLateWakeup() {
    // Packet 1 is overtaken at 6 ms, before its limit at 15 ms. Observing both
    // times at once must not turn that into an expired hold.
    const UdpPolicy policy{.delay = 5ms, .hold = {{.packet = 1, .behind = 1, .limit = 10ms}}};
    LaneRun         late(policy), punctual(policy);
    for (auto *run : {&late, &punctual}) {
        run->arrive("1", 0ms);
        run->arrive("2", 1ms);
        run->arrive("3", 2ms);
    }
    late.release(1h);
    for (auto time = 1ms; time <= 20ms; ++time) {
        punctual.release(time);
    }

    for (const auto *run : {&late, &punctual}) {
        EXPECT_EQ(run->sent, (Payloads{"2", "1", "3"}));
        EXPECT_EQ(run->lane.counters().reordered, 1U);
        EXPECT_EQ(run->lane.counters().holdsExpired, 0U);
    }
}

[[gentest::test("lane/overflow")]]
inline void laneOverflow() {
    LaneRun run({.drop = {4}, .delay = 10ms, .queueLimit = 2});
    for (const char *payload : {"1", "2", "3", "4"}) {
        run.arrive(payload, 0ms);
    }
    auto counters = run.lane.counters();
    EXPECT_EQ(counters.queued, 2U);
    EXPECT_EQ(counters.overflowed, 1U);
    EXPECT_EQ(counters.dropped, 1U);

    // A due datagram leaves before the next arrival needs its slot.
    run.arrive("5", 10ms);
    run.release(20ms);
    EXPECT_EQ(run.sent, (Payloads{"1", "2", "5"}));
    counters = run.lane.counters();
    EXPECT_EQ(counters.received, 5U);
    EXPECT_EQ(counters.forwarded, 3U);
    EXPECT_EQ(counters.overflowed, 1U);

    // Without a delay, a burst larger than the queue passes through it.
    LaneRun burst({.queueLimit = 1});
    for (int i = 0; i != 5; ++i) {
        burst.arrive("x", 0ms);
    }
    EXPECT_EQ(burst.sent.size(), 5U);
    EXPECT_EQ(burst.lane.counters().overflowed, 0U);
}

[[gentest::test("lane/send_failure")]]
inline void laneSendFailure() {
    LaneRun run({});
    run.arrive("1", 0ms);
    run.result = std::make_error_code(std::errc::message_size);
    run.arrive("2", 0ms);
    run.result = {};
    run.arrive("3", 0ms);

    const auto counters = run.lane.counters();
    EXPECT_EQ(counters.forwarded, 2U);
    EXPECT_EQ(counters.sendFailed, 1U);
    EXPECT_TRUE(counters.sendError == std::errc::message_size);
}

[[gentest::test("lane/failed_overtaking")]]
inline void laneFailedOvertaking() {
    // Datagram 2 never leaves, so datagram 1 must wait for datagram 3.
    LaneRun run({.hold = {{.packet = 1, .behind = 1}}});
    run.arrive("1", 0ms);
    run.result = std::make_error_code(std::errc::no_buffer_space);
    run.arrive("2", 0ms);
    run.result = {};
    run.arrive("3", 0ms);

    EXPECT_EQ(run.sent, (Payloads{"2", "3", "1"}));
    const auto counters = run.lane.counters();
    EXPECT_EQ(counters.sendFailed, 1U);
    EXPECT_EQ(counters.forwarded, 2U);
    EXPECT_EQ(counters.reordered, 1U);
    EXPECT_EQ(counters.holdsExpired, 0U);
}

[[gentest::test("lane/queuing_failure")]]
inline void laneQueuingFailure() {
    // No string can be this long, so copying the payload throws before reading it.
    LaneRun           run({.delay = 10ms});
    const std::size_t impossible = std::string().max_size() + 1;
    EXPECT_THROW(run.arrive(std::string_view("x", impossible), 0ms), std::length_error);

    // The packet was read, so it needs an outcome.
    const auto counters = run.lane.counters();
    EXPECT_EQ(counters.received, 1U);
    EXPECT_EQ(counters.discarded, 1U);
    EXPECT_EQ(counters.queued, 0U);
}

[[gentest::test("lane/discard")]]
inline void laneDiscard() {
    LaneRun run({.delay = 10ms});
    run.arrive("1", 0ms);
    run.arrive("2", 0ms);
    run.lane.unexpected();
    run.lane.discard();
    run.release(1h);

    EXPECT_TRUE(run.sent.empty());
    const auto counters = run.lane.counters();
    EXPECT_EQ(counters.received, 2U);
    EXPECT_EQ(counters.discarded, 2U);
    EXPECT_EQ(counters.queued, 0U);
    EXPECT_EQ(counters.unexpected, 1U);
}

[[gentest::test("lane/match_faults")]]
inline void laneMatchFaults() {
    // Only requests are numbered. The delay applies to every packet.
    const auto request = [](std::string_view payload) { return payload.starts_with("request"); };
    LaneRun    run({.match = request, .drop = {2}, .delay = 5ms, .hold = {{.packet = 1, .behind = 1}}});
    for (const char *payload : {"ping-1", "request-1", "ping-2", "request-2", "ping-3", "request-3", "ping-4"}) {
        run.arrive(payload, 0ms);
    }
    EXPECT_TRUE(run.sent.empty());

    // Request 1 waits for another request, however many pings leave first.
    run.release(5ms);
    EXPECT_EQ(run.sent, (Payloads{"ping-1", "ping-2", "ping-3", "request-3", "request-1", "ping-4"}));
    const auto counters = run.lane.counters();
    EXPECT_EQ(counters.received, 7U);
    EXPECT_EQ(counters.dropped, 1U);
    EXPECT_EQ(counters.reordered, 1U);
    EXPECT_EQ(counters.holdsExpired, 0U);
}

[[gentest::test("lane/match_retry")]]
inline void laneMatchRetry() {
    // A retry has the same bytes, so it is the second packet that matches. It
    // overtakes the original, and the receiver gets the request twice.
    LaneRun run({.match = [](std::string_view payload) { return payload == "request-2"; }, .hold = {{.packet = 1, .behind = 1}}});
    run.arrive("request-1", 0ms);
    run.arrive("request-2", 0ms);
    run.arrive("request-3", 0ms);
    EXPECT_EQ(run.sent, (Payloads{"request-1", "request-3"}));
    run.arrive("request-2", 10ms);
    EXPECT_EQ(run.sent, (Payloads{"request-1", "request-3", "request-2", "request-2"}));
    EXPECT_EQ(run.lane.counters().reordered, 1U);
}

[[gentest::test("lane/invalid_policy")]]
inline void laneInvalidPolicy() {
    const auto rejected = [](UdpPolicy policy) {
        try {
            const detail::UdpLane lane(std::move(policy));
            return false;
        } catch (const std::invalid_argument &) { return true; }
    };
    EXPECT_TRUE(!rejected({}));
    EXPECT_TRUE(!rejected({.drop = {1}, .hold = {{.packet = 2}}, .queueLimit = 2}));

    EXPECT_TRUE(rejected({.drop = {0}}));
    EXPECT_TRUE(rejected({.drop = {3, 3}}));
    EXPECT_TRUE(rejected({.delay = -1ms}));
    EXPECT_TRUE(rejected({.delay = std::chrono::milliseconds::max()}));
    EXPECT_TRUE(rejected({.queueLimit = 0}));
    EXPECT_TRUE(rejected({.queueLimit = 1025}));
    EXPECT_TRUE(rejected({.hold = {{.packet = 0}}}));
    EXPECT_TRUE(rejected({.hold = {{.packet = 1}, {.packet = 1}}}));
    EXPECT_TRUE(rejected({.drop = {1}, .hold = {{.packet = 1}}}));
    EXPECT_TRUE(rejected({.hold = {{.packet = 1, .behind = 0}}}));
    EXPECT_TRUE(rejected({.hold = {{.packet = 1, .limit = 0ms}}}));
    EXPECT_TRUE(rejected({.hold = {{.packet = 1, .limit = std::chrono::milliseconds::max()}}}));
    // Held datagrams alone could fill this queue, so nothing could overtake them.
    EXPECT_TRUE(rejected({.hold = {{.packet = 1}}, .queueLimit = 1}));
}
} // namespace udp_relay_tests
