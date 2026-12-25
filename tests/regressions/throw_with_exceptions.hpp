#pragma once

#include "support/foreign_task.hpp"

#include <string>

namespace regressions {

// Defined in a library built with exceptions, for cases built without them.
[[noreturn]] void throw_runtime_error(const std::string &message);
[[noreturn]] void throw_int(int value);
auto              throw_in_foreign_task(std::string message) -> test_support::ForeignTask;

} // namespace regressions
