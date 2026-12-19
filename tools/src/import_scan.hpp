#pragma once

#include <filesystem>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace clang {
class Preprocessor;
}

namespace gentest::codegen {

// Reject unsupported imports during the existing discovery pass.
void reject_named_imports(clang::Preprocessor &preprocessor, std::string_view message);

// Module builds need provider names before Clang can load their PCMs.
std::vector<std::string> parse_imported_named_modules_from_source(const std::filesystem::path &path, std::string_view current_module_name,
                                                                  const std::vector<std::filesystem::path> &include_search_paths,
                                                                  std::span<const std::string>              command_line);

} // namespace gentest::codegen
