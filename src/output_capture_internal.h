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

[[noreturn]] void failProcessExit() noexcept;

} // namespace gentest::detail
