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

UdpLane::Rules::Rules(UdpPolicy policy)
    : match(std::move(policy.match)), drop(policy.drop.begin(), policy.drop.end()), delay(policy.delay), limit(policy.queueLimit) {
    require(limit >= 1 && limit <= maximumQueue, "UDP queue limit must be between 1 and 1024");
    require(delay >= 0ms && delay <= maximumWait, "UDP delay must fit in a non-negative int of milliseconds");
    require(!drop.contains(0) && drop.size() == policy.drop.size(), "dropped UDP packets must be unique numbers from 1");

    // A held datagram keeps its queue slot. Leave one for those that overtake it.
    require(policy.hold.size() < limit, "UDP queue limit must exceed the number of held packets");
    for (const auto &rule : policy.hold) {
        require(rule.packet != 0 && !drop.contains(rule.packet) && hold.emplace(rule.packet, rule).second,
                "held UDP packets must be unique numbers from 1 that are not dropped");
        require(rule.behind != 0, "a held UDP packet must follow at least one other");
        require(rule.limit > 0ms && rule.limit <= maximumWait, "UDP hold limit must fit in a positive int of milliseconds");
    }
}

void UdpLane::arrive(Rules &rules, std::string_view payload, bool matched, Time now, Send send) {
    // Datagrams that are already due must not make this one overflow.
    release(now);

    ++counters_.received;
    const auto number = matched ? ++rules.matched : 0;
    if (rules.drop.contains(number)) {
        ++counters_.dropped;
    } else if (queue_.size() >= rules.limit) {
        ++counters_.overflowed;
    } else {
        // Queuing can run out of memory.
        try {
            Entry entry{.arrival  = counters_.received,
                        .numbered = matched,
                        .payload  = std::string(payload),
                        .send     = std::move(send),
                        .due      = now + rules.delay,
                        .at       = now + rules.delay,
                        .behind   = 0};
            if (const auto hold = rules.hold.find(number); hold != rules.hold.end()) {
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

auto UdpLane::release(Time now) -> bool {
    const auto waiting = queue_.size();
    for (;;) {
        const auto next = std::ranges::min_element(queue_, {}, [](const Entry &entry) { return std::tie(entry.at, entry.arrival); });
        if (next == queue_.end() || next->at > now) {
            return queue_.size() != waiting;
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

        // Policy numbers restart on a change. Arrival order spans policies.
        if (!entry.numbered) {
            continue;
        }
        for (auto &held : queue_) {
            if (held.arrival > entry.arrival || held.behind == 0) {
                continue;
            }
            --held.behind;
            if (held.behind == 0) {
                // A faster replacement policy cannot shorten the old delay.
                held.at = std::max(held.due, entry.at);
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
