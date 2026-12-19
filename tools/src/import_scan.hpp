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

// Header registration checks imports in Clang's existing discovery pass.
void reject_header_imports(clang::Preprocessor &preprocessor);

// Module builds need provider names before Clang can load their PCMs.
std::vector<std::string> parse_imported_named_modules_from_source(const std::filesystem::path &path, std::string_view current_module_name,
                                                                  const std::vector<std::filesystem::path> &include_search_paths,
                                                                  std::span<const std::string>              command_line);

} // namespace gentest::codegen
