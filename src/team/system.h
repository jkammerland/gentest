#pragma once

// What a team needs from the operating system.

#include "protocol.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <fmt/format.h>
#include <iostream>
#include <memory>
#include <optional>
#include <random>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gentest::detail::team {

// How a process ended, according to the system.
struct ProcessEnd {
    enum class Kind : std::uint8_t { exited, killed, unknown };
    Kind          kind = Kind::unknown;
    std::uint32_t code = 0;
    // It was stopped while the system saved its core dump, so nothing tells what killed it.
    bool cut_short = false;

    [[nodiscard]] auto success() const -> bool { return kind == Kind::exited && code == 0; }
    // Whether endAsCrash() can have done this.
    [[nodiscard]] auto plannedCrash() const -> bool;
    // Whether Hub::stopProcesses() can have done this.
    [[nodiscard]] auto stopped() const -> bool;
    [[nodiscard]] auto describe() const -> std::string;
};

// One end of a private channel between two processes.
class Stream {
  public:
    using Native                 = std::intptr_t;
    static constexpr Native none = -1;

    Stream() = default;
    explicit Stream(Native native) : native_(native) {}
    Stream(Stream &&other) noexcept : native_(other.release()) {}
    Stream &operator=(Stream &&other) noexcept {
        if (this != &other) {
            close();
            native_ = other.release();
        }
        return *this;
    }
    Stream(const Stream &)            = delete;
    Stream &operator=(const Stream &) = delete;
    ~Stream() { close(); }

    // False if the other end is gone or the time is up.
    [[nodiscard]] auto write(std::span<const std::byte> bytes, Clock::time_point deadline) const -> bool;

    enum class Read : std::uint8_t { data, closed, timeout };
    [[nodiscard]] auto read(FrameBuffer &into, Clock::time_point deadline) const -> Read;

    [[nodiscard]] auto native() const -> Native { return native_; }
    [[nodiscard]] auto release() -> Native { return std::exchange(native_, none); }
    void               close();

  private:
    Native native_ = none;
};

// Bytes for a process that may not read them yet.
class Outbox {
  public:
    void add(std::span<const std::byte> bytes) { bytes_.insert(bytes_.end(), bytes.begin(), bytes.end()); }

    [[nodiscard]] auto empty() const -> bool { return bytes_.size() == sent_; }
    [[nodiscard]] auto front(std::size_t most) const -> std::span<const std::byte> {
        const auto left = std::span(bytes_).subspan(sent_);
        return left.first(std::min(left.size(), most));
    }
    // Moving the rest forward each time would take ever longer for a reader that is far behind.
    void remove(std::size_t count) {
        sent_ += count;
        if (sent_ < bytes_.size() / 2)
            return;
        bytes_.erase(bytes_.begin(), bytes_.begin() + static_cast<std::ptrdiff_t>(sent_));
        sent_ = 0;
    }
    void clear() {
        bytes_.clear();
        sent_ = 0;
    }

  private:
    Bytes       bytes_;
    std::size_t sent_ = 0;
};

// Tells a restarted program its mode, its token and, on Windows, the handle of its channel.
inline constexpr const char *mode_variable = "GENTEST_PRIVATE_TEAM_MODE";

// A new random token each time.
[[nodiscard]] inline auto newToken() -> std::string {
    std::random_device random;
    return fmt::format("{:08x}{:08x}{:08x}{:08x}", random(), random(), random(), random());
}

// Whether the file on disk is still the program that is running.
[[nodiscard]] auto programIdentity() -> std::string;

// The part of a private mode that only the program which started this one can know.
struct PrivateMode {
    std::string mode;
    std::string token;
    Stream      stream;
};
// Empty in an ordinary run. Ends the process if the environment asks for a private mode without its channel.
[[nodiscard]] auto readPrivateMode() -> std::optional<PrivateMode>;

[[nodiscard]] auto processId() -> std::int64_t;
[[noreturn]] void  endAsCrash();
// Flush all streams and end, without exit handlers or the destructors of any library.
[[noreturn]] void endNow(int status);

// What the standard streams still hold would be lost with a process that is stopped.
inline void flushOutput() {
    std::cout.flush();
    std::clog.flush();
    (void)std::fflush(stdout);
    (void)std::fflush(stderr);
}
// Only in a coverage build: write the counters, as an exit handler would.
void saveCoverage();

// The test's own handle on its supervisor and everything that the supervisor starts.
class SupervisorProcess {
  public:
    explicit SupervisorProcess(std::string_view mode);
    ~SupervisorProcess();
    SupervisorProcess(const SupervisorProcess &)            = delete;
    SupervisorProcess &operator=(const SupervisorProcess &) = delete;

    [[nodiscard]] auto stream() -> Stream & { return stream_; }
    [[nodiscard]] auto ended() -> bool;
    // Kill everything that is left. A supervisor that finished has done so itself. False if it can't be confirmed.
    [[nodiscard]] auto stop(bool finished) -> bool;
    // After stop(): how it ended, unless stop() did that.
    [[nodiscard]] auto end() const -> const std::optional<ProcessEnd> &;

  private:
    struct Impl;
    Stream                stream_;
    std::unique_ptr<Impl> impl_;
};

// Watches the supervisor's channels and processes from one thread, and never blocks on one of them.
class Hub {
  public:
    struct Event {
        enum class Kind : std::uint8_t { bytes, closed, ended };
        std::size_t peer = 0;
        Kind        kind{};
        Bytes       bytes;
        ProcessEnd  end{};
    };

    Hub();
    ~Hub();
    Hub(const Hub &)            = delete;
    Hub &operator=(const Hub &) = delete;

    auto adopt(Stream stream) -> std::size_t;
    // Start this program again in a private mode. Throws std::system_error.
    auto launch(std::string_view mode) -> std::size_t;

    void               send(std::size_t peer, Bytes bytes);
    [[nodiscard]] auto sent(std::size_t peer) const -> bool;

    // What happened, which may be nothing even before the time is up. Everything that a
    // process sent comes before its end, even if another program still holds its channel.
    [[nodiscard]] auto wait(Clock::time_point deadline) -> std::vector<Event>;

    // Whether the system is ending it already. How it ended is known only later: a core dump and much memory take time.
    [[nodiscard]] auto isEnding(std::size_t peer) const -> bool;

    // None of them can react to the end of another one.
    void               stopProcesses();
    [[nodiscard]] auto processesGone() -> bool;

    // Kill what the processes started and left behind, then end this process.
    [[noreturn]] void end();

  private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace gentest::detail::team
