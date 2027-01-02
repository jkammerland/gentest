#pragma once

#include "gentest/udp_relay.h"

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>

namespace gentest::detail {

// One direction of a relay: numbering, policy, queue and counters. The caller
// supplies the time and each datagram's send, so scheduling needs no clock or
// socket.
class UdpLane {
  public:
    using Time = std::chrono::steady_clock::time_point;
    using Send = std::function<std::error_code(std::string_view)>;

    // A packet keeps the rules in effect when it was read, even while a
    // user matcher runs without the relay lock.
    struct Rules {
        explicit Rules(UdpPolicy policy);

        std::function<bool(std::string_view)> match;
        std::set<std::uint64_t>               drop;
        std::map<std::uint64_t, UdpHold>      hold;
        std::chrono::milliseconds             delay;
        std::size_t                           limit;
        std::uint64_t                         matched{};
    };

    explicit UdpLane(UdpPolicy policy) : rules_(std::make_shared<Rules>(std::move(policy))) {}
    [[nodiscard]] auto rules() const -> std::shared_ptr<Rules> { return rules_; }
    void               swapRules(std::shared_ptr<Rules> &replacement) { rules_.swap(replacement); }

    // Only a matched datagram has a number in the policy. If this throws, the
    // datagram counts as discarded.
    void arrive(Rules &rules, std::string_view payload, bool matched, Time now, Send send);
    void abandon();
    void drop();
    void dropQueued();
    void unexpected() { ++counters_.unexpected; }

    // Send everything scheduled up to now, in the order it was scheduled. A
    // late call produces the same order as a punctual one.
    auto               release(Time now) -> bool;
    [[nodiscard]] auto next() const -> std::optional<Time>;

    void               discard();
    [[nodiscard]] auto counters() const -> UdpCounters;

  private:
    struct Entry {
        std::uint64_t arrival;
        bool          numbered;
        std::string   payload;
        Send          send;
        Time          due;
        Time          at;
        std::size_t   behind;
    };

    std::shared_ptr<Rules> rules_;
    std::vector<Entry>     queue_;
    UdpCounters            counters_;
};

} // namespace gentest::detail
