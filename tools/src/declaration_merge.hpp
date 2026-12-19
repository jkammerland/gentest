#pragma once

#include "model.hpp"

namespace gentest::codegen {

// Validate every header occurrence before retaining one owner per entity.
bool merge_header_declaration_occurrences(std::vector<TestCaseInfo> &cases, std::vector<FixtureDeclInfo> &fixtures);

} // namespace gentest::codegen
