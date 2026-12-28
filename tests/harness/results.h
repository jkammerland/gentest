#pragma once

#include "gentest/process.h"

namespace harness_tests {
inline auto exitedWith(const gentest::ProcessResult &result, unsigned long code) -> bool {
    return result.exit == gentest::ProcessExit::exited && result.status == code;
}
inline auto signaledBy(const gentest::ProcessResult &result, int signal) -> bool {
    return result.exit == gentest::ProcessExit::signaled && result.status == static_cast<unsigned long>(signal);
}
} // namespace harness_tests
