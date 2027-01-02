#include "udp_lane.h"

#include <algorithm>
#include <limits>
#include <stdexcept>
#include <tuple>
#include <utility>

namespace gentest::detail {
namespace {
using namespace std::chrono_literals;

constexpr std::size_t maximumQueue = 1024;
constexpr auto        maximumWait  = std::chrono::milliseconds(std::numeric_limits<int>::max());

void require(bool valid, const char *message) {
    if (!valid) {
        throw std::invalid_argument(message);
    }
}
} // namespace

UdpLane::UdpLane(UdpPolicy policy)
    : match_(std::move(policy.match)), drop_(policy.drop.begin(), policy.drop.end()), delay_(policy.delay), limit_(policy.queueLimit) {
    require(limit_ >= 1 && limit_ <= maximumQueue, "UDP queue limit must be between 1 and 1024");
    require(delay_ >= 0ms && delay_ <= maximumWait, "UDP delay must fit in a non-negative int of milliseconds");
    require(!drop_.contains(0) && drop_.size() == policy.drop.size(), "dropped UDP packets must be unique numbers from 1");

    // A held datagram keeps its queue slot. Leave one for those that overtake it.
    require(policy.hold.size() < limit_, "UDP queue limit must exceed the number of held packets");
    for (const auto &hold : policy.hold) {
        require(hold.packet != 0 && !drop_.contains(hold.packet) && hold_.emplace(hold.packet, hold).second,
                "held UDP packets must be unique numbers from 1 that are not dropped");
        require(hold.behind != 0, "a held UDP packet must follow at least one other");
        require(hold.limit > 0ms && hold.limit <= maximumWait, "UDP hold limit must fit in a positive int of milliseconds");
    }
}

void UdpLane::arrive(std::string_view payload, bool matched, Time now, Send send) {
    // Datagrams that are already due must not make this one overflow.
    release(now);

    ++counters_.received;
    const auto number = matched ? ++matched_ : 0;
    if (drop_.contains(number)) {
        ++counters_.dropped;
    } else if (queue_.size() == limit_) {
        ++counters_.overflowed;
    } else {
        // Queuing can run out of memory.
        try {
            Entry entry{.arrival = counters_.received,
                        .number  = number,
                        .payload = std::string(payload),
                        .send    = std::move(send),
                        .at      = now + delay_,
                        .behind  = 0};
            if (const auto hold = hold_.find(number); hold != hold_.end()) {
                entry.at += hold->second.limit;
                entry.behind = hold->second.behind;
            }
            queue_.push_back(std::move(entry));
        } catch (...) {
            ++counters_.discarded;
            throw;
        }
    }
    release(now);
}

void UdpLane::drop() {
    ++counters_.received;
    ++counters_.dropped;
}

void UdpLane::dropQueued() {
    counters_.dropped += queue_.size();
    queue_.clear();
}

void UdpLane::abandon() {
    ++counters_.received;
    ++counters_.discarded;
}

void UdpLane::release(Time now) {
    for (;;) {
        const auto next = std::ranges::min_element(queue_, {}, [](const Entry &entry) { return std::tie(entry.at, entry.arrival); });
        if (next == queue_.end() || next->at > now) {
            return;
        }
        const auto entry = std::move(*next);
        queue_.erase(next);
        if (entry.behind != 0) {
            ++counters_.holdsExpired;
        }

        if (const auto error = entry.send(entry.payload)) {
            ++counters_.sendFailed;
            counters_.sendError = error;
            continue;
        }
        ++counters_.forwarded;

        // This datagram overtook every earlier one that is still held. One
        // without a number is 0 here, so it never counts towards a hold.
        for (auto &held : queue_) {
            if (held.number > entry.number || held.behind == 0) {
                continue;
            }
            --held.behind;
            if (held.behind == 0) {
                held.at = entry.at;
                ++counters_.reordered;
            }
        }
    }
}

auto UdpLane::next() const -> std::optional<Time> {
    const auto next = std::ranges::min_element(queue_, {}, &Entry::at);
    return next == queue_.end() ? std::nullopt : std::optional(next->at);
}

void UdpLane::discard() {
    counters_.discarded += queue_.size();
    queue_.clear();
}

auto UdpLane::counters() const -> UdpCounters {
    auto result   = counters_;
    result.queued = queue_.size();
    return result;
}

} // namespace gentest::detail
