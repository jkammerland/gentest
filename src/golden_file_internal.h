#pragma once

#include <string_view>

namespace gentest::runner {

auto approveGoldenFile(std::string_view actual_arg, std::string_view baseline_arg, bool utf8_paths) -> int;

} // namespace gentest::runner
