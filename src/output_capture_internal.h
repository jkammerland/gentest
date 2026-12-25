#pragma once

#include <cstddef>
#include <iosfwd>
#include <span>
#include <string>
#include <string_view>
#include <utility>

namespace gentest::detail {

// Framework log and live-status output bypasses an active descriptor capture.
auto frameworkStdout() -> std::ostream &;
void writeFrameworkStderrLine(std::string_view message);
auto frameworkTerminalSize() -> std::pair<std::size_t, std::size_t>;

// Creates the output state now, so that it outlives an exit handler registered afterwards. Other threads can still use
// it when that handler runs.
void prepareFrameworkOutput();

// Whether this process is inside a run that std::exit() must not end quietly.
auto runInProgress() noexcept -> bool;

// For exit handlers: flushes the standard streams, prints the message and one line per detail, and ends the process
// with status 1. It does not wait for a thread that is writing framework output.
[[noreturn]] void failProcessExit(std::string_view message, std::span<const std::string> details) noexcept;

} // namespace gentest::detail
