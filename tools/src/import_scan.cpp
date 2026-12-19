#include "import_scan.hpp"

#include "scan_utils.hpp"

#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/Module.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <fstream>
#include <memory>
#include <optional>
#include <system_error>
#include <unordered_set>

namespace gentest::codegen {
namespace {

// Clang reports explicit imports after processing conditional branches and
// includes. A missing provider still invokes moduleImport with a null module.
class NamedImportGuard final : public clang::PPCallbacks {
  public:
    NamedImportGuard(clang::DiagnosticsEngine &diagnostics, std::string_view message) : diagnostics_(diagnostics), message_(message) {}

    void moduleImport(clang::SourceLocation location, clang::ModuleIdPath path, const clang::Module *imported) override {
        if (path.empty() || (imported && !imported->isNamedModule()))
            return;

        const auto id = diagnostics_.getCustomDiagID(clang::DiagnosticsEngine::Error, "%0");
        diagnostics_.Report(location, id) << llvm::StringRef(message_);
    }

  private:
    clang::DiagnosticsEngine &diagnostics_;
    std::string_view          message_;
};

} // namespace

void reject_named_imports(clang::Preprocessor &preprocessor, std::string_view message) {
    preprocessor.addPPCallbacks(std::make_unique<NamedImportGuard>(preprocessor.getDiagnostics(), message));
}

std::vector<std::string> parse_imported_named_modules_from_source(const std::filesystem::path &path, std::string_view current_module_name,
                                                                  const std::vector<std::filesystem::path> &include_search_paths,
                                                                  std::span<const std::string>              command_line) {
    using namespace scan;
    const auto        partition_sep = current_module_name.find(':');
    const std::string current_primary_module =
        current_module_name.empty() ? std::string{} : std::string(current_module_name.substr(0, partition_sep));

    std::vector<std::string>        imports;
    std::unordered_set<std::string> seen;

    auto resolve_scan_include = [&](const std::filesystem::path &including_file,
                                    const ScanIncludeDirective  &include) -> std::optional<std::filesystem::path> {
        if (include.header.empty() || include.angled) {
            return std::nullopt;
        }
        const std::filesystem::path include_path{include.header};
        std::error_code             ec;
        auto                        local_candidate = (including_file.parent_path() / include_path).lexically_normal();
        if (std::filesystem::exists(local_candidate, ec)) {
            return local_candidate;
        }
        ec.clear();
        for (const auto &dir : include_search_paths) {
            if (dir.empty()) {
                continue;
            }
            auto candidate = (dir / include_path).lexically_normal();
            if (std::filesystem::exists(candidate, ec)) {
                return candidate;
            }
            ec.clear();
        }
        return std::nullopt;
    };

    std::unordered_set<std::string> visited_paths;
    auto scan_file = [&](const auto &self, const std::filesystem::path &scan_path, const ScanStreamState &parent) -> void {
        std::error_code   ec;
        const auto        canonical_scan_path = std::filesystem::weakly_canonical(scan_path, ec);
        const std::string visit_key           = ec ? scan_path.lexically_normal().generic_string() : canonical_scan_path.generic_string();
        if (!visited_paths.insert(visit_key).second) {
            return;
        }

        std::ifstream in(scan_path);
        if (!in) {
            return;
        }

        ScanStreamState scan_state;
        scan_state.source_path          = scan_path;
        scan_state.source_directory     = scan_path.parent_path();
        scan_state.include_search_paths = default_scan_include_search_paths(scan_state.source_directory, include_search_paths);
        // This supplements clang-scan-deps for provider lookup only. Do not
        // propagate guesses about nested conditions into the including file.
        scan_state.object_like_macros = parent.object_like_macros;

        std::string line;
        std::string pending;
        bool        pending_active = false;
        while (std::getline(in, line)) {
            const bool branch_active_before = scan_state.current_branch_active;
            const auto processed            = process_scan_physical_line(line, scan_state);
            if (processed.is_preprocessor && branch_active_before) {
                const auto include_directive = parse_include_directive_from_scan_line(line);
                if (include_directive.has_value()) {
                    if (const auto resolved = resolve_scan_include(scan_path, *include_directive); resolved.has_value()) {
                        self(self, *resolved, scan_state);
                    }
                }
            }
            if (!processed.is_active_code) {
                continue;
            }

            for (const auto &statement : split_scan_statements(processed.stripped)) {
                if (!pending_active) {
                    if (!looks_like_import_scan_prefix(statement)) {
                        continue;
                    }
                    pending        = statement;
                    pending_active = true;
                } else {
                    pending.push_back(' ');
                    pending.append(statement);
                }

                if (statement.find(';') == std::string::npos) {
                    continue;
                }

                auto import_name = parse_imported_module_name_from_scan_line(pending);
                pending.clear();
                pending_active = false;
                if (!import_name.has_value()) {
                    continue;
                }
                if (import_name->front() == ':') {
                    if (current_primary_module.empty()) {
                        continue;
                    }
                    *import_name = current_primary_module + *import_name;
                }
                if (seen.insert(*import_name).second) {
                    imports.push_back(*import_name);
                }
            }
        }
    };

    ScanStreamState initial;
    populate_scan_macros_from_command_line(initial, command_line);
    scan_file(scan_file, path, initial);
    return imports;
}

} // namespace gentest::codegen
