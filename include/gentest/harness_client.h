#pragma once

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>

namespace gentest::harness {

namespace detail {
struct ChannelAccess;
}

using Deadline = std::chrono::steady_clock::time_point;

// Structs in the harness headers gain members at the end in later releases.
// Initialize and read them by member name rather than by position.

struct Message {
    // The application chooses its tags. The harness never interprets them.
    std::uint32_t tag{};
    std::string   payload{};
};

// The channel is closed and every message queued before that has been received.
class ChannelClosed : public std::runtime_error {
  public:
    ChannelClosed() : std::runtime_error("shared-memory channel closed") {}
};

// A launched program's message queue to the test and back. It doesn't use the
// network under test, so it keeps working when a test drops every packet. The
// program and the test must be built with the same gentest version.
//
// Using a moved-from channel throws std::logic_error. A broken channel, such as
// one whose peer died while it held the queue, throws std::runtime_error and
// never ChannelClosed.
class Channel {
  public:
    // Messages queued in each direction, and bytes in one payload.
    static constexpr std::size_t capacity   = 16;
    static constexpr std::size_t maxPayload = 4096;

    // Attach to the test that launched this program. Throws std::runtime_error
    // if a harness session didn't launch it.
    [[nodiscard]] static auto fromEnvironment() -> Channel;

    ~Channel();
    Channel(Channel &&) noexcept;
    auto operator=(Channel &&) noexcept -> Channel &;
    Channel(const Channel &)                     = delete;
    auto operator=(const Channel &) -> Channel & = delete;

    // Queue a copy of the message. Throws std::length_error if the payload is
    // too large, ChannelClosed after a close, and std::runtime_error if the
    // queue is full.
    void send(const Message &message);

    // As above, but return false if the queue is full.
    [[nodiscard]] auto trySend(const Message &message) -> bool;

    // Wait for the next message. Throws ChannelClosed at the end of the stream
    // and std::runtime_error at the deadline or when stop is requested.
    [[nodiscard]] auto receive(Deadline deadline, const std::stop_token &stop = {}) -> Message;

    // Return the next message, or nothing if none is queued. Throws
    // ChannelClosed at the end of the stream.
    [[nodiscard]] auto tryReceive() -> std::optional<Message>;

    // Close both directions. Messages that are already queued stay readable.
    void close() noexcept;

    // Becomes readable when tryReceive() may have something to report. The
    // channel owns it: add it to an event loop, but don't read or close it.
    [[nodiscard]] auto notificationFd() const -> int;

  private:
    friend struct detail::ChannelAccess;
    struct Impl;
    explicit Channel(std::unique_ptr<Impl> impl) noexcept;
    [[nodiscard]] auto    open() const -> Impl &;
    std::unique_ptr<Impl> impl_;
};

} // namespace gentest::harness
