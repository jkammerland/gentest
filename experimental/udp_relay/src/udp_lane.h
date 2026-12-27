#pragma once

#include "gentest/udp_relay.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>

namespace gentest::harness::detail {

// One direction of a relay: numbering, policy, queue and counters. The caller
// supplies the time and the send, so scheduling needs no clock or socket.
class UdpLane {
  public:
    using Time = std::chrono::steady_clock::time_point;
    using Send = std::function<std::error_code(std::string_view)>;

    explicit UdpLane(UdpPolicy policy);

    void arrive(std::string_view payload, Time now, const Send &send);
    void unexpected() { ++counters_.unexpected; }

    // Send everything scheduled up to now, in the order it was scheduled. A
    // late call produces the same order as a punctual one.
    void               release(Time now, const Send &send);
    [[nodiscard]] auto next() const -> std::optional<Time>;

    void               discard();
    [[nodiscard]] auto counters() const -> UdpCounters;

  private:
    struct Entry {
        std::uint64_t number;
        std::string   payload;
        Time          at;
        std::size_t   behind;
    };

    std::set<std::uint64_t>          drop_;
    std::map<std::uint64_t, UdpHold> hold_;
    std::chrono::milliseconds        delay_;
    std::size_t                      limit_;
    std::vector<Entry>               queue_;
    UdpCounters                      counters_;
};

} // namespace gentest::harness::detail
