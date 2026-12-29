#pragma once

#include "system.h"

#include <cstdint>
#include <source_location>
#include <string>
#include <string_view>

namespace gentest::detail::team {

// The functions that programs restarted for a team can run.
struct Function {
    void (*entry)(const Bytes &) = nullptr;
    std::string text;
};
[[nodiscard]] auto findFunction(std::uint64_t index) -> const Function *;

// Call before anything else that a test run does. Doesn't return in a program that was restarted for a team.
void runPrivateMode();

[[noreturn]] void runSupervisor(Stream stream);
[[noreturn]] void runMember(Stream stream);

// Tell the supervisor at once, before the function continues. Does nothing outside a team's process.
void forwardFailure(std::string_view text, std::string_view file, unsigned line);
// Give a log line to the test. False outside a team's process.
[[nodiscard]] auto forwardLog(std::string_view text) -> bool;
// Fail if this is a team's process, where only the test itself can decide this.
auto rejectInTeamProcess(std::string_view what, const std::source_location &loc) -> bool;

} // namespace gentest::detail::team
