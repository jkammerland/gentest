#pragma once

// What the test, its supervisor and the processes of a team send each other.

#include "gentest/detail/team_wire.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace gentest::detail::team {

using Clock = std::chrono::steady_clock;

inline constexpr std::size_t   max_value    = (std::size_t{16} << 20U) + 16; // 16 MiB of bytes, and how they are encoded.
inline constexpr std::size_t   max_frame    = max_value + (std::size_t{1} << 20U);
inline constexpr std::size_t   max_text     = std::size_t{256} << 10U; // For one failure.
inline constexpr std::size_t   max_name     = 200;
inline constexpr std::uint32_t max_failures = 1000; // For one process.

// How long stopping the processes may take, after the result is known or the time is up.
inline constexpr std::chrono::milliseconds cleanup_time{2000};
// How much longer the test waits for a supervisor that doesn't answer.
inline constexpr std::chrono::milliseconds supervisor_margin{5000};

enum class Op : std::uint8_t {
    // To a restarted program, from the one that started it.
    greeting, // text: the token that its environment has too.
    // To the test or the supervisor, from a restarted program.
    hello, // text: the program's identity.

    // To a process.
    begin,   // object: the function's index, text: the function, name: the process, value: the arguments.
    reply,   // The request is done. value: what it gives.
    empty,   // The channel is closed and has no more values.
    refused, // text: why the request is a mistake.

    // From a process: requests, which get one answer each. where: the call.
    set,
    wait,
    send,
    receive,
    close,
    arrive,

    // From a process: what happens to it.
    failure,  // text, file, line; object: a FailureKind.
    log,      // text
    crash,    // It is about to crash on purpose. object: how many failures it has sent.
    returned, // object: how many failures it has sent; line: a Return; text: a skip's reason.

    // To the test, from the supervisor.
    issue, // text, file, line; object: a FailureKind. It also forwards log.
    skip,  // text: the reason.
    done,  // object: how many issues were sent.
};

// xfail() on the test covers what the functions found. It never covers a crash, a hang or misuse.
enum class FailureKind : std::uint32_t { found, other };

enum class Return : std::uint32_t { finished, failed, skipped };

struct Message {
    Op            op{};
    std::uint32_t object = 0;
    std::uint32_t line   = 0;
    std::string   text;
    std::string   file;
    std::string   name;
    std::string   where;
    Bytes         value;
};

enum class ObjectKind : std::uint8_t { event, channel, barrier };

struct ObjectPlan {
    ObjectKind    kind{};
    std::string   name;
    std::uint64_t capacity = 0;
};

struct ProcessPlan {
    std::string                name;
    std::uint64_t              function = 0;
    std::string                function_text;
    bool                       expect_crash = false;
    std::vector<std::uint32_t> holds; // The events, channels and barriers that it was given.
};

// The arguments follow, one message for each process.
struct Plan {
    std::int64_t             deadline   = 0; // On the steady clock, which every process on a machine shares.
    std::int64_t             timeout_ms = 0;
    std::vector<ObjectPlan>  objects;
    std::vector<ProcessPlan> processes;
};

inline auto packFrame(std::span<const std::byte> body) -> Bytes {
    const auto size = static_cast<std::uint32_t>(body.size());
    Bytes      frame;
    frame.reserve(body.size() + 4);
    for (const unsigned shift : {0U, 8U, 16U, 24U})
        frame.push_back(static_cast<std::byte>((size >> shift) & 0xffU));
    frame.insert(frame.end(), body.begin(), body.end());
    return frame;
}

template <class T> auto frame(const T &value) -> Bytes { return packFrame(encode(value)); }

// Cuts a stream of bytes into frames.
class FrameBuffer {
  public:
    void append(std::span<const std::byte> bytes) { bytes_.insert(bytes_.end(), bytes.begin(), bytes.end()); }

    // The next whole frame, if it has arrived.
    template <class T> auto next() -> std::optional<T> {
        if (broken_ || size() < 4)
            return {};
        std::size_t body = 0;
        for (std::size_t i = 0; i < 4; ++i)
            body |= std::to_integer<std::size_t>(bytes_[start_ + i]) << (8 * i);
        if (body > max_frame) {
            broken_ = true;
            return {};
        }
        if (size() < body + 4)
            return {};

        auto value = decode<T>(std::span(bytes_).subspan(start_ + 4, body));
        broken_    = !value;
        start_ += body + 4;
        if (start_ == bytes_.size() || start_ > max_text) {
            bytes_.erase(bytes_.begin(), bytes_.begin() + static_cast<std::ptrdiff_t>(start_));
            start_ = 0;
        }
        return value;
    }

    [[nodiscard]] auto partial() const -> bool { return size() != 0; }
    // Whether something other than a frame arrived.
    [[nodiscard]] auto broken() const -> bool { return broken_; }

  private:
    [[nodiscard]] auto size() const -> std::size_t { return bytes_.size() - start_; }

    Bytes       bytes_;
    std::size_t start_  = 0;
    bool        broken_ = false;
};

} // namespace gentest::detail::team
