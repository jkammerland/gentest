#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <initializer_list>
#include <memory>
#include <span>
#include <string_view>
#include <system_error>
#include <vector>

namespace gentest {

// These structs gain members at the end in later releases. Initialize and read
// them by member name rather than by position.

// Send one packet later than the packets that follow it.
struct UdpHold {
    std::uint64_t packet{};
    // Release after this many later packets have left, or once the limit has
    // passed since the packet was due.
    std::size_t               behind{1};
    std::chrono::milliseconds limit{1000};
};

// Faults for one direction. The delay and the queue limit apply to every
// packet, drop and hold only to the numbered ones.
struct UdpPolicy {
    // Number a packet if this returns true, or every packet if it is empty. It
    // runs on the relay's thread, and stop() waits for it. The payload is only
    // valid during the call. If it throws, forwarding stops.
    std::function<bool(std::string_view)> match{};
    // Numbers start at 1 and include packets dropped later.
    std::vector<std::uint64_t> drop{};
    std::chrono::milliseconds  delay{};
    std::vector<UdpHold>       hold{};
    std::size_t                queueLimit{256};
};

// Each received packet has one outcome:
// received == forwarded + dropped + overflowed + sendFailed + discarded + queued
struct UdpCounters {
    std::uint64_t received{};
    // The operating system accepted the packet. This doesn't prove delivery.
    std::uint64_t forwarded{};
    // Lost to a policy or a blocked link.
    std::uint64_t dropped{};
    std::uint64_t overflowed{};
    std::uint64_t sendFailed{};
    // Read by the relay but not sent before it stopped or failed.
    std::uint64_t discarded{};
    std::uint64_t queued{};

    // Holds that ended behind the requested packets, or at their limit.
    std::uint64_t reordered{};
    std::uint64_t holdsExpired{};

    // Packets from a program that start() excludes. They are never numbered or
    // forwarded, and success() ignores them.
    std::uint64_t unexpected{};
    // The latest reason for sendFailed. Forwarding continues after it.
    std::error_code sendError{};
};

struct UdpRelayStatus {
    UdpCounters leftToRight{};
    UdpCounters rightToLeft{};
    // Why forwarding stopped early: a receive or polling failure, lack of
    // memory, or std::errc::operation_canceled if a policy's match threw.
    std::error_code error{};

    // Forwarding never stopped early, and the relay lost only the packets that
    // a policy dropped. The operating system can lose others before the relay
    // reads them, so compare received with the number sent.
    [[nodiscard]] bool success() const noexcept {
        return !error && leftToRight.overflowed + leftToRight.sendFailed + rightToLeft.overflowed + rightToLeft.sendFailed == 0;
    }
};

// Forwards UDP between two programs on 127.0.0.1 and applies a policy to each
// direction. Only status() and waitUntil() may also run on other threads.
class UdpRelay {
  public:
    // Bind both ports. Throws std::invalid_argument for an invalid policy and
    // std::system_error if the sockets can't be created.
    explicit UdpRelay(UdpPolicy leftToRight = {}, UdpPolicy rightToLeft = {});
    ~UdpRelay();
    UdpRelay(const UdpRelay &)            = delete;
    UdpRelay &operator=(const UdpRelay &) = delete;

    // The left program sends to leftPort() and sees every packet come from it.
    [[nodiscard]] auto leftPort() const noexcept -> std::uint16_t;
    [[nodiscard]] auto rightPort() const noexcept -> std::uint16_t;

    // Start forwarding to the right program's port. The left program is the
    // latest one to send to leftPort(), so its port may be unknown or change.
    // Each reply goes to the one that was latest when the relay read the reply.
    //
    // Throws std::invalid_argument for port 0 or one of the relay's own ports,
    // std::logic_error if the relay was already started or stopped, and
    // std::system_error if its thread can't start.
    void start(std::uint16_t rightProgram);

    // As above, but accept only packets from leftProgram on the left.
    void start(std::uint16_t leftProgram, std::uint16_t rightProgram);

    [[nodiscard]] auto status() const -> UdpRelayStatus;

    // Test the current status, then wait for changes until the deadline.
    // The predicate runs on the caller's thread without a relay lock.
    // Returns false if time runs out or forwarding ends without a match.
    [[nodiscard]] auto waitUntil(std::chrono::steady_clock::time_point              deadline,
                                 const std::function<bool(const UdpRelayStatus &)> &condition) const -> bool;

    // Discard queued packets, close the ports and return the final counters.
    [[nodiscard]] auto stop() -> UdpRelayStatus;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

// One directed link, identified by the two ports returned by addPeer().
struct UdpLink {
    std::uint16_t from{};
    std::uint16_t to{};
};

struct UdpLinkStatus {
    std::uint16_t from{};
    std::uint16_t to{};
    bool          blocked{};
    UdpCounters   counters{};
};

struct UdpNetworkStatus {
    std::vector<UdpLinkStatus> links;
    // Datagrams from unknown programs or without a configured link.
    std::uint64_t   unexpected{};
    std::error_code error{};

    // Throws std::invalid_argument if the link does not exist.
    [[nodiscard]] auto link(std::uint16_t from, std::uint16_t to) const -> UdpCounters;
    // As for UdpRelay, unexpected senders and intentional drops are allowed.
    [[nodiscard]] auto success() const noexcept -> bool;
};

// A directed graph of UDP programs on 127.0.0.1. Only status() and
// waitUntil() may also run on other threads.
class UdpNetwork {
  public:
    UdpNetwork();
    ~UdpNetwork();
    UdpNetwork(const UdpNetwork &)            = delete;
    UdpNetwork &operator=(const UdpNetwork &) = delete;

    // Register the program's bound port. Other programs send to the returned
    // port and see packets from this program arrive from that same port.
    [[nodiscard]] auto addPeer(std::uint16_t programPort) -> std::uint16_t;

    // Add each direction separately, using the ports returned by addPeer().
    // Finish configuring peers and links before calling start().
    void addLink(std::uint16_t from, std::uint16_t to, UdpPolicy policy = {});
    void start();

    // Block or restore one direction before or during forwarding. Blocking
    // drops queued packets and packets still being matched. Packets read
    // while blocked are dropped without advancing policy numbers. Before
    // restoring, wait for the expected drops in status().
    void setBlocked(std::uint16_t from, std::uint16_t to, bool blocked);

    // Change all listed links together. Unknown links throw
    // std::invalid_argument before any link changes.
    void setBlocked(std::span<const UdpLink> links, bool blocked);
    void setBlocked(std::initializer_list<UdpLink> links, bool blocked) {
        setBlocked(std::span<const UdpLink>(links.begin(), links.size()), blocked);
    }

    // Apply new rules to subsequently read packets, starting again at
    // packet 1. Counters, queued packets and their deadlines are preserved.
    void setPolicy(std::uint16_t from, std::uint16_t to, UdpPolicy policy);

    [[nodiscard]] auto status() const -> UdpNetworkStatus;

    // As for UdpRelay, check the current status and wait for changes.
    [[nodiscard]] auto waitUntil(std::chrono::steady_clock::time_point                deadline,
                                 const std::function<bool(const UdpNetworkStatus &)> &condition) const -> bool;

    [[nodiscard]] auto stop() -> UdpNetworkStatus;

  private:
    struct State;
    std::unique_ptr<State> state_;
};

} // namespace gentest
