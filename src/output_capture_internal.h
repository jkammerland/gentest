#pragma once

#include <cstddef>
#include <iosfwd>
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
void prepareLogSinks();
// For exit handlers: flushes the standard streams, prints the message and ends the process with status 1. It does not
// wait for a thread that is writing framework output.
[[noreturn]] void failProcessExit(std::string_view message) noexcept;

} // namespace gentest::detail
