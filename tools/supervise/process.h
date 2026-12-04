#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace gentest::supervisor {

enum class ChildExit { exited, signaled, timedOut };

struct ChildResult {
    ChildExit exit;
    // Natural exit code or POSIX termination signal. Zero on timeout.
    unsigned long status;
};

// Run one child in the standalone supervisor. An empty output path inherits
// stdout and stderr. Otherwise both streams go to the caller's new capture file.
// The callback may inspect progress and returns true when a deadline expires.
auto runChild(const std::vector<std::string> &command, const std::filesystem::path &output, const std::function<bool()> &expired,
              std::chrono::milliseconds pollInterval = std::chrono::milliseconds(10)) -> ChildResult;

} // namespace gentest::supervisor
