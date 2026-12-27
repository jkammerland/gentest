#pragma once

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <functional>
#include <gentest/process.h>
#include <string>
#include <system_error>
#include <vector>

namespace gentest::supervisor {

#ifndef _WIN32
// Set up the liveness pipe and its fallback close range before fork.
struct GuardianPipe {
    int reader;
    int writer;
    int last;
};

auto makeGuardianPipe(long openMax) -> GuardianPipe;
void closeGuardianDescriptors(int writer, int last) noexcept;
#endif

enum class ChildExit { exited, signaled, timedOut };

struct ChildResult {
    ChildExit exit;
    // Natural exit code or POSIX termination signal. Zero on timeout.
    unsigned long status;
};

// In library mode the host owns signal dispositions. Report cleanup errors
// independently so they cannot overwrite the initiating failure.
struct Owner {
    std::function<void()>         launched;
    std::vector<std::error_code> &cleanupErrors;
    const ProcessOptions         &options;
    ProcessResult                &result;
};

// Limit work on each stream per turn so a continuous writer cannot starve
// another stream, the stop request or the deadline.
struct Capture {
    ProcessOutput *output{};
    std::size_t    limit{};

    void append(const char *data, std::size_t count) const {
        const auto keep = std::min(count, limit - output->bytes.size());
        output->bytes.append(data, keep);
        if (keep < count)
            output->truncated = true;
    }
};

using Clock         = std::chrono::steady_clock;
using ChildDeadline = std::function<Clock::time_point()>;

struct Deadlines {
    Clock::time_point active;
    Clock::time_point stop = Clock::time_point::max();

    [[nodiscard]] auto earliest() const -> Clock::time_point { return std::min(active, stop); }
};

// An observable exit wins, including after a delayed wakeup or marker I/O.
// Check the clock after marker I/O before choosing the next wait.
template <typename Poll, typename Now = decltype(&Clock::now)>
bool waitForExit(const ChildDeadline &nextDeadline, Clock::duration pollInterval, Poll poll, Now now = &Clock::now) {
    auto delay = Clock::duration::zero();
    while (!poll(delay)) {
        const auto deadline = nextDeadline();
        const auto current  = now();
        if (current >= deadline)
            return poll(Clock::duration::zero());
        delay = std::min(pollInterval, deadline - current);
    }
    return true;
}

// Run one child in the standalone supervisor or library. An empty output path inherits
// stdout and stderr. Otherwise both streams go to the caller's new capture file.
// The callback observes progress and returns the earliest active deadline.
auto runChild(const std::vector<std::string> &command, const std::filesystem::path &output, const ChildDeadline &nextDeadline,
              std::chrono::milliseconds pollInterval = std::chrono::milliseconds(10), Owner *owner = nullptr) -> ChildResult;

} // namespace gentest::supervisor
