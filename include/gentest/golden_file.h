#pragma once

#include "gentest/detail/runtime_export.h"

#include <filesystem>
#include <source_location>

namespace gentest {

// Compare the bytes of two files and report a nonfatal failure on a difference.
GENTEST_RUNTIME_API void expect_golden_file(const std::filesystem::path &actual, const std::filesystem::path &baseline,
                                            const std::source_location &location = std::source_location::current());

} // namespace gentest
