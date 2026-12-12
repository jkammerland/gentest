#pragma once

#include <chrono>
#include <filesystem>
#include <functional>
#include <string>
#include <system_error>
#include <vector>

namespace gentest::supervisor {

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
};

// Run one child in the standalone supervisor or library. An empty output path inherits
// stdout and stderr. Otherwise both streams go to the caller's new capture file.
// The callback may inspect progress and returns true when a deadline expires.
auto runChild(const std::vector<std::string> &command, const std::filesystem::path &output, const std::function<bool()> &expired,
              std::chrono::milliseconds pollInterval = std::chrono::milliseconds(10), Owner *owner = nullptr) -> ChildResult;

} // namespace gentest::supervisor
