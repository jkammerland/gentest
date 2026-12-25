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

// Creates the output state now, so that it outlives an exit handler registered afterwards.
void prepareFrameworkOutput();
// For exit handlers: prints the message, flushes the standard streams and ends the process with status 1.
[[noreturn]] void failProcessExit(std::string_view message) noexcept;

} // namespace gentest::detail
