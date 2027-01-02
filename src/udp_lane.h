#pragma once

#include "gentest/udp_relay.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace gentest::detail {

// One direction of a relay: numbering, policy, queue and counters. The caller
// supplies the time and each datagram's send, so scheduling needs no clock or
// socket.
class UdpLane {
  public:
    using Time = std::chrono::steady_clock::time_point;
    using Send = std::function<std::error_code(std::string_view)>;

    explicit UdpLane(UdpPolicy policy);

    // Runs the test's own function, so call it without holding a lock.
    [[nodiscard]] auto matches(std::string_view payload) const -> bool { return !match_ || match_(payload); }

    // Only a matched datagram has a number in the policy. If this throws, the
    // datagram counts as discarded.
    void arrive(std::string_view payload, bool matched, Time now, Send send);
    void abandon();
    void drop();
    void dropQueued();
    void unexpected() { ++counters_.unexpected; }

    // Send everything scheduled up to now, in the order it was scheduled. A
    // late call produces the same order as a punctual one.
    void               release(Time now);
    [[nodiscard]] auto next() const -> std::optional<Time>;

    void               discard();
    [[nodiscard]] auto counters() const -> UdpCounters;

  private:
    struct Entry {
        std::uint64_t arrival;
        std::uint64_t number; // In the policy, or 0.
        std::string   payload;
        Send          send;
        Time          at;
        std::size_t   behind;
    };

    std::function<bool(std::string_view)> match_;
    std::set<std::uint64_t>               drop_;
    std::map<std::uint64_t, UdpHold>      hold_;
    std::chrono::milliseconds             delay_;
    std::size_t                           limit_;
    std::vector<Entry>                    queue_;
    std::uint64_t                         matched_{};
    UdpCounters                           counters_;
};

} // namespace gentest::detail
