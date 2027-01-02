#pragma once

#include "gentest/test.h"
#include "gentest/udp_relay.h"
#include "socket.h"

#include <chrono>
#include <concepts>
#include <cstdint>
#include <string>
#include <thread>

namespace udp_relay_tests {
using namespace gentest::asserts;
using gentest::UdpCounters;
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
} // namespace udp_relay_tests
