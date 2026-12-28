#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <system_error>
#include <vector>

namespace gentest::harness {

// Send one datagram later than the datagrams that follow it.
struct UdpHold {
    std::uint64_t packet{};
    // Release after this many later datagrams have left, or once the limit has
    // passed since the datagram was due.
    std::size_t               behind{1};
    std::chrono::milliseconds limit{1000};
};

// Faults for one direction. Packet numbers start at 1 and count the datagrams
// that arrive from the configured peer, including those dropped later.
struct UdpPolicy {
    std::vector<std::uint64_t> drop{};
    std::chrono::milliseconds  delay{};
    std::vector<UdpHold>       hold{};
    std::size_t                queueLimit{256};
};

// received == forwarded + dropped + overflowed + sendFailed + discarded + queued
struct UdpCounters {
    std::uint64_t received{};
    // The operating system accepted the datagram. This doesn't prove delivery.
    std::uint64_t forwarded{};
    std::uint64_t dropped{};
    std::uint64_t overflowed{};
    std::uint64_t sendFailed{};
    // Still queued when the relay stopped or failed.
    std::uint64_t discarded{};
    std::uint64_t queued{};

    // Holds that ended behind the requested datagrams, or at their limit.
    std::uint64_t reordered{};
    std::uint64_t holdsExpired{};

    // Datagrams from any other source. They are never numbered or forwarded.
    std::uint64_t   unexpected{};
    std::error_code sendError;
};

struct UdpRelayStatus {
    UdpCounters leftToRight, rightToLeft;
    // A receive or polling failure, or lack of memory. Forwarding stopped then.
    std::error_code error;
};

// Experimental. Forwards UDP between two programs on 127.0.0.1 and applies a
// policy to each direction. One thread owns the relay; status() is thread-safe.
class UdpRelay {
  public:
    // Bind both ports. Throws std::invalid_argument for an invalid policy and
    // std::system_error if the sockets can't be created.
    explicit UdpRelay(UdpPolicy leftToRight = {}, UdpPolicy rightToLeft = {});
    ~UdpRelay();
    UdpRelay(const UdpRelay &)            = delete;
    UdpRelay &operator=(const UdpRelay &) = delete;

    // The left peer sends to leftPort() and sees every datagram come from it.
    [[nodiscard]] auto leftPort() const noexcept -> std::uint16_t;
    [[nodiscard]] auto rightPort() const noexcept -> std::uint16_t;

    // Forward between the ports the peers have bound. Call this once.
    void start(std::uint16_t leftPeer, std::uint16_t rightPeer);

    [[nodiscard]] auto status() const -> UdpRelayStatus;

    // Discard queued datagrams, close the ports and return the final counters.
    auto stop() -> UdpRelayStatus;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace gentest::harness
