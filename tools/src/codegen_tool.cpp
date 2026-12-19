#include "artifact_manifest.hpp"
#include "discovery.hpp"
#include "discovery_cache.hpp"
#include "emit.hpp"
#include "log.hpp"
#include "mock_discovery.hpp"
#include "mock_domain_plan.hpp"
#include "mock_manifest.hpp"
#include "model.hpp"
#include "module_cache.hpp"
#include "parallel_for.hpp"
#include "scan_utils.hpp"
#include "source_inspection.hpp"
#include "tooling_support.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <clang/ASTMatchers/ASTMatchFinder.h>
#include <clang/Basic/Diagnostic.h>
#include <clang/Basic/DiagnosticOptions.h>
#include <clang/Basic/Version.h>
#include <clang/Driver/Driver.h>
#include <clang/Driver/ToolChain.h>
#if CLANG_VERSION_MAJOR >= 22
#include <clang/Options/Options.h>
#else
#include <clang/Driver/Options.h>
#endif
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/TextDiagnosticPrinter.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Sema/SemaConsumer.h>
#include <clang/Tooling/ArgumentsAdjusters.h>
#include <clang/Tooling/CompilationDatabase.h>
#include <clang/Tooling/JSONCompilationDatabase.h>
#include <clang/Tooling/Tooling.h>
#include <cstddef>
#include <cstdlib>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <functional>
#include <iterator>
#include <llvm/ADT/IntrusiveRefCntPtr.h>
#include <llvm/ADT/SmallString.h>
#include <llvm/ADT/SmallVector.h>
#include <llvm/ADT/Statistic.h>
#include <llvm/Option/ArgList.h>
#include <llvm/Support/CommandLine.h>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/FormatVariadic.h>
#include <llvm/Support/InitLLVM.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/Process.h>
#include <llvm/Support/Program.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/StringSaver.h>
#include <llvm/Support/TargetSelect.h>
#include <llvm/Support/raw_ostream.h>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

using namespace clang;
using namespace clang::tooling;
using namespace clang::ast_matchers;
using gentest::codegen::CollectorOptions;
using gentest::codegen::FixtureDeclCollector;
using gentest::codegen::FixtureDeclInfo;
using gentest::codegen::MockBackend;
using gentest::codegen::MockUsageCollector;
using gentest::codegen::register_mock_matchers;
using gentest::codegen::resolve_free_fixtures;
using gentest::codegen::SourceDeclMatcher;
using gentest::codegen::SourceTraversalPolicy;
using gentest::codegen::TestCaseCollector;
using gentest::codegen::TestCaseInfo;

static constexpr std::string_view kMissingCompdbSyntheticCommandMarker = "__gentest_missing_compdb_entry__";

namespace {
#if CLANG_VERSION_MAJOR >= 22
namespace driver_options = clang;
#else
namespace driver_options = clang::driver;
#endif
using gentest::codegen::scan::is_global_module_fragment_scan_line;
using gentest::codegen::scan::is_preprocessor_directive_scan_line;
using gentest::codegen::scan::is_private_module_fragment_scan_line;
using gentest::codegen::scan::looks_like_import_scan_prefix;
using gentest::codegen::scan::looks_like_named_module_scan_prefix;
using gentest::codegen::scan::named_module_name_from_source_file;
using gentest::codegen::scan::normalize_scan_directive_line;
using gentest::codegen::scan::normalize_scan_module_preamble_source;
using gentest::codegen::scan::parse_imported_module_name_from_scan_line;
using gentest::codegen::scan::parse_include_directive_from_scan_line;
using gentest::codegen::scan::parse_include_header_from_scan_line;
using gentest::codegen::scan::parse_named_module_name_from_scan_line;
using gentest::codegen::scan::populate_scan_macros_from_command_line;
using gentest::codegen::scan::process_scan_physical_line;
using gentest::codegen::scan::split_scan_statements;
using gentest::codegen::scan::strip_comments_for_line_scan;
using gentest::codegen::scan::trim_ascii_copy;

struct ModuleSourceShape {
    std::optional<std::string> module_name;
    bool                       exported_module_declaration = false;
    bool                       has_private_module_fragment = false;
};

std::optional<std::string>           get_env_value(std::string_view name);
std::string                          normalize_compdb_lookup_path(std::string_view path, std::string_view directory);
clang::tooling::CommandLineArguments expand_compile_command_response_files(const clang::tooling::CommandLineArguments &command_line,
                                                                           std::string_view                            working_directory,
                                                                           bool skip_module_map_response_files);
std::vector<std::filesystem::path>
scan_include_search_paths_from_compile_commands(const std::vector<clang::tooling::CompileCommand> &commands,
                                                const std::filesystem::path                       &source_path);

template <typename T> void ignore_cleanup_result([[maybe_unused]] T &&result) {}

// --quiet-clang consumer: drops warnings and remarks, but still counts and
// prints errors (with their notes). An ignoring consumer never counts errors,
// so a translation unit that failed to parse would be reported as success and
// silently produce an empty registration.
class ErrorOnlyDiagnosticConsumer final : public clang::DiagnosticConsumer {
  public:
    explicit ErrorOnlyDiagnosticConsumer(std::unique_ptr<clang::DiagnosticConsumer> printer) : printer_(std::move(printer)) {}

    void BeginSourceFile(const clang::LangOptions &lang_options, const clang::Preprocessor *preprocessor) override {
        printer_->BeginSourceFile(lang_options, preprocessor);
    }

    void EndSourceFile() override { printer_->EndSourceFile(); }

    void HandleDiagnostic(clang::DiagnosticsEngine::Level level, const clang::Diagnostic &info) override {
        if (level >= clang::DiagnosticsEngine::Error) {
            clang::DiagnosticConsumer::HandleDiagnostic(level, info);
            printer_->HandleDiagnostic(level, info);
            forward_notes_ = true;
            return;
        }
        if (level == clang::DiagnosticsEngine::Note && forward_notes_) {
            printer_->HandleDiagnostic(level, info);
            return;
        }
        forward_notes_ = false;
    }

  private:
    std::unique_ptr<clang::DiagnosticConsumer> printer_;
    bool                                       forward_notes_ = false;
};

bool enforce_unique_base_names(std::vector<TestCaseInfo> &cases) {
    if (cases.empty()) {
        return true;
    }

    std::vector<std::size_t> order(cases.size());
    for (std::size_t i = 0; i < cases.size(); ++i) {
        order[i] = i;
    }
    std::ranges::sort(order, [&](std::size_t lhs, std::size_t rhs) {
        const auto &a = cases[lhs];
        const auto &b = cases[rhs];
        return std::tie(a.base_name, a.filename, a.line, a.display_name, a.qualified_name) <
               std::tie(b.base_name, b.filename, b.line, b.display_name, b.qualified_name);
    });

    std::unordered_map<std::string, std::string> first_location;
    std::unordered_set<std::string>              reported;
    std::vector<bool>                            keep(cases.size(), true);
    bool                                         ok = true;

    for (const auto idx : order) {
        const auto &c = cases[idx];
        if (c.base_name.empty()) {
            continue;
        }
        const std::string here = fmt::format("{}:{}", c.filename, c.line);
        auto              it   = first_location.find(c.base_name);
        if (it == first_location.end()) {
            first_location.emplace(c.base_name, here);
            continue;
        }
        if (it->second == here) {
            continue; // template instantiations from the same declaration
        }
        ok        = false;
        keep[idx] = false;

        const std::string report_key = fmt::format("{}\n{}", c.base_name, here);
        if (reported.insert(report_key).second) {
            gentest::codegen::log_err("gentest_codegen: duplicate test name '{}' at {} (previously declared at {})\n", c.base_name, here,
                                      it->second);
        }
    }

    // Base names can differ while the registered names collide: test("p")
    // with parameters(i, 1) and a separate test("p(1)") both register "p(1)".
    // Uniqueness is a property of the final display name.
    std::unordered_map<std::string, std::string> first_display_location;
    for (const auto idx : order) {
        if (!keep[idx]) {
            continue;
        }
        const auto &c = cases[idx];
        if (c.display_name.empty()) {
            continue;
        }
        const std::string here = fmt::format("{}:{}", c.filename, c.line);
        auto              it   = first_display_location.find(c.display_name);
        if (it == first_display_location.end()) {
            first_display_location.emplace(c.display_name, here);
            continue;
        }
        if (it->second == here) {
            continue; // the same declaration seen through more than one scan slot
        }
        ok        = false;
        keep[idx] = false;

        const std::string report_key = fmt::format("display\n{}\n{}", c.display_name, here);
        if (reported.insert(report_key).second) {
            gentest::codegen::log_err("gentest_codegen: duplicate test name '{}' at {} (previously declared at {})\n", c.display_name, here,
                                      it->second);
        }
    }

    if (!ok) {
        std::vector<TestCaseInfo> filtered;
        filtered.reserve(cases.size());
        for (std::size_t i = 0; i < cases.size(); ++i) {
            if (keep[i]) {
                filtered.push_back(std::move(cases[i]));
            }
        }
        cases = std::move(filtered);
    }

    return ok;
}

bool merge_header_declaration_occurrences(std::vector<TestCaseInfo> &cases, std::vector<FixtureDeclInfo> &fixtures) {
    const auto context_label = [](std::string_view context, std::size_t slot) {
        return context.empty() ? fmt::format("input {}", slot) : std::string(context);
    };
    const auto fixture_owner_key = [](const FixtureDeclInfo &item) {
        // File-entry unique IDs make alias detection reliable, but their
        // device/inode values are not stable between workspaces. Select an
        // owner by target slot and source spelling before using the opaque
        // declaration identity as a final tie-breaker.
        return std::tie(item.scan_slot, item.filename, item.line, item.tu_filename, item.declaration_site_key);
    };

    // Shared fixtures are merged and validated before case dependency
    // resolution. Keep the isolated scan occurrences alive for context-local
    // lookup, but emit exactly one canonical fixture registration.
    std::map<std::string, std::map<std::size_t, std::vector<FixtureDeclInfo>>> fixtures_by_site;
    for (const auto &fixture : fixtures) {
        fixtures_by_site[fixture.declaration_site_key][fixture.scan_slot].push_back(fixture);
    }

    struct FixtureSite {
        std::string                  key;
        std::string                  entity;
        std::vector<FixtureDeclInfo> occurrences;
    };
    std::vector<FixtureSite> fixture_sites;
    bool                     ok = true;
    for (auto &[site_key, by_slot] : fixtures_by_site) {
        FixtureSite site{.key = site_key};
        for (auto &[_, slot_occurrences] : by_slot) {
            std::ranges::sort(slot_occurrences, {}, fixture_owner_key);
            const auto &candidate = slot_occurrences.front();
            if (site.occurrences.empty()) {
                site.entity = candidate.entity_key;
                site.occurrences.push_back(candidate);
                continue;
            }
            const auto &first = site.occurrences.front();
            if (candidate.entity_key != site.entity || candidate.semantic_fingerprint != first.semantic_fingerprint) {
                gentest::codegen::log_err("gentest_codegen: header fixture declaration differs between compile contexts:\n"
                                          "  {}:{} [{}]\n"
                                          "  {}:{} [{}]\n",
                                          first.filename, first.line, context_label(first.scan_context, first.scan_slot),
                                          candidate.filename, candidate.line, context_label(candidate.scan_context, candidate.scan_slot));
                ok = false;
            }
            site.occurrences.push_back(candidate);
        }
        fixture_sites.push_back(std::move(site));
    }
    if (!ok) {
        return false;
    }

    std::map<std::string, std::vector<std::size_t>> fixture_sites_by_entity;
    for (std::size_t idx = 0; idx < fixture_sites.size(); ++idx) {
        fixture_sites_by_entity[fixture_sites[idx].entity].push_back(idx);
    }
    std::vector<FixtureDeclInfo> canonical_fixtures;
    for (auto &[_, site_indices] : fixture_sites_by_entity) {
        std::ranges::sort(site_indices, [&](std::size_t lhs, std::size_t rhs) { return fixture_sites[lhs].key < fixture_sites[rhs].key; });
        const FixtureDeclInfo *owner = nullptr;
        for (const std::size_t site_idx : site_indices) {
            for (const auto &candidate : fixture_sites[site_idx].occurrences) {
                if (owner == nullptr || fixture_owner_key(candidate) < fixture_owner_key(*owner)) {
                    owner = &candidate;
                }
            }
        }
        if (owner == nullptr) {
            gentest::codegen::log_err("gentest_codegen: internal error: fixture entity has no declaration owner\n");
            return false;
        }
        const auto &canonical_meta = *owner;
        for (const std::size_t site_idx : site_indices) {
            const auto &candidate = fixture_sites[site_idx].occurrences.front();
            if (candidate.semantic_fingerprint != canonical_meta.semantic_fingerprint) {
                gentest::codegen::log_err("gentest_codegen: annotated fixture redeclarations differ:\n"
                                          "  {}:{} [{}]\n"
                                          "  {}:{} [{}]\n",
                                          canonical_meta.filename, canonical_meta.line,
                                          context_label(canonical_meta.scan_context, canonical_meta.scan_slot), candidate.filename,
                                          candidate.line, context_label(candidate.scan_context, candidate.scan_slot));
                ok = false;
            }
        }
        if (!ok) {
            continue;
        }

        FixtureDeclInfo merged      = *owner;
        merged.registration_header  = owner->filename;
        merged.filename             = canonical_meta.filename;
        merged.line                 = canonical_meta.line;
        merged.declaration_site_key = canonical_meta.declaration_site_key;
        canonical_fixtures.push_back(std::move(merged));
    }
    if (!ok) {
        return false;
    }

    if (!resolve_free_fixtures(cases, fixtures)) {
        return false;
    }

    const auto resolved_case_fingerprint = [](const TestCaseInfo &item) {
        std::string fingerprint = item.semantic_fingerprint;
        for (const auto &fixture : item.free_fixtures) {
            fingerprint += fmt::format("|resolved-fixture:{}:{}:{}:{}", fixture.type_name, fixture.registry_name,
                                       static_cast<int>(fixture.scope), fixture.suite_name);
        }
        return fingerprint;
    };
    const auto sort_case_occurrences = [&](std::vector<TestCaseInfo> &items) {
        std::ranges::sort(items, [&](const TestCaseInfo &lhs, const TestCaseInfo &rhs) {
            return std::tuple{resolved_case_fingerprint(lhs), lhs.display_name, lhs.qualified_name, lhs.call_arguments} <
                   std::tuple{resolved_case_fingerprint(rhs), rhs.display_name, rhs.qualified_name, rhs.call_arguments};
        });
    };
    const auto case_semantics = [&](const std::vector<TestCaseInfo> &items) {
        std::vector<std::string> result;
        result.reserve(items.size());
        for (const auto &item : items) {
            result.push_back(resolved_case_fingerprint(item));
        }
        return result;
    };

    // A conditional declaration can move between distinct token sites (for
    // example #if branches) and can therefore evade a pure site-key group.
    // Compare each qualified Gentest entity inventory across the scan contexts
    // that observed it before target-wide duplicate-name validation.
    std::map<std::string, std::map<std::size_t, std::vector<const TestCaseInfo *>>> context_inventories;
    for (const auto &item : cases) {
        context_inventories[fmt::format("{}|{}", item.qualified_name, item.base_name)][item.scan_slot].push_back(&item);
    }
    for (auto &[_, by_slot] : context_inventories) {
        if (by_slot.size() < 2) {
            continue;
        }
        const auto inventory_for = [&](const std::vector<const TestCaseInfo *> &items) {
            std::vector<std::string> inventory;
            inventory.reserve(items.size());
            for (const auto *item : items) {
                inventory.push_back(resolved_case_fingerprint(*item));
            }
            std::ranges::sort(inventory);
            const auto tail = std::ranges::unique(inventory);
            inventory.erase(tail.begin(), inventory.end());
            return inventory;
        };
        const auto first_it = by_slot.begin();
        const auto expected = inventory_for(first_it->second);
        for (auto it = std::next(first_it); it != by_slot.end(); ++it) {
            if (inventory_for(it->second) == expected) {
                continue;
            }
            const auto &first     = *first_it->second.front();
            const auto &candidate = *it->second.front();
            gentest::codegen::log_err("gentest_codegen: header declaration differs between compile contexts:\n"
                                      "  {}:{} [{}]\n"
                                      "  {}:{} [{}]\n",
                                      first.filename, first.line, context_label(first.scan_context, first.scan_slot), candidate.filename,
                                      candidate.line, context_label(candidate.scan_context, candidate.scan_slot));
            ok = false;
        }
    }
    if (!ok) {
        return false;
    }

    std::map<std::string, std::map<std::size_t, std::vector<TestCaseInfo>>> cases_by_site;
    for (auto &item : cases) {
        cases_by_site[item.declaration_site_key][item.scan_slot].push_back(std::move(item));
    }
    struct CaseSite {
        std::string                            key;
        std::string                            entity;
        std::vector<std::vector<TestCaseInfo>> occurrences;
    };
    std::vector<CaseSite> case_sites;
    for (auto &[site_key, by_slot] : cases_by_site) {
        CaseSite                 site{.key = site_key};
        std::vector<std::string> expected;
        for (auto &[_, slot_occurrences] : by_slot) {
            sort_case_occurrences(slot_occurrences);
            const auto semantics = case_semantics(slot_occurrences);
            if (site.occurrences.empty()) {
                expected    = semantics;
                site.entity = slot_occurrences.front().entity_key;
            } else if (semantics != expected || slot_occurrences.front().entity_key != site.entity) {
                const auto &first     = site.occurrences.front().front();
                const auto &candidate = slot_occurrences.front();
                gentest::codegen::log_err("gentest_codegen: header declaration differs between compile contexts:\n"
                                          "  {}:{} [{}]\n"
                                          "  {}:{} [{}]\n",
                                          first.filename, first.line, context_label(first.scan_context, first.scan_slot),
                                          candidate.filename, candidate.line, context_label(candidate.scan_context, candidate.scan_slot));
                ok = false;
            }
            site.occurrences.push_back(std::move(slot_occurrences));
        }
        case_sites.push_back(std::move(site));
    }
    if (!ok) {
        return false;
    }

    std::map<std::string, std::vector<std::size_t>> case_sites_by_entity;
    for (std::size_t idx = 0; idx < case_sites.size(); ++idx) {
        case_sites_by_entity[case_sites[idx].entity].push_back(idx);
    }

    std::vector<TestCaseInfo> canonical_cases;
    for (auto &[_, site_indices] : case_sites_by_entity) {
        std::ranges::sort(site_indices, [&](std::size_t lhs, std::size_t rhs) { return case_sites[lhs].key < case_sites[rhs].key; });
        const std::vector<TestCaseInfo> *owner_cases = nullptr;
        std::string                      owner_site_key;
        for (const std::size_t site_idx : site_indices) {
            const auto &site = case_sites[site_idx];
            for (const auto &occurrence : site.occurrences) {
                const auto owner_key = std::tuple{occurrence.front().scan_slot, occurrence.front().filename, occurrence.front().line,
                                                  occurrence.front().tu_filename, site.key};
                if (owner_cases == nullptr ||
                    owner_key < std::tuple{owner_cases->front().scan_slot, owner_cases->front().filename, owner_cases->front().line,
                                           owner_cases->front().tu_filename, owner_site_key}) {
                    owner_cases    = &occurrence;
                    owner_site_key = site.key;
                }
            }
        }
        if (owner_cases == nullptr) {
            gentest::codegen::log_err("gentest_codegen: internal error: case entity has no declaration owner\n");
            return false;
        }
        const auto &canonical_metadata = *owner_cases;
        const auto  expected_semantics = case_semantics(canonical_metadata);
        for (const std::size_t site_idx : site_indices) {
            const auto &candidate_cases = case_sites[site_idx].occurrences.front();
            if (case_semantics(candidate_cases) != expected_semantics) {
                const auto &first     = canonical_metadata.front();
                const auto &candidate = candidate_cases.front();
                gentest::codegen::log_err("gentest_codegen: annotated redeclarations of one entity differ:\n"
                                          "  {}:{} [{}]\n"
                                          "  {}:{} [{}]\n",
                                          first.filename, first.line, context_label(first.scan_context, first.scan_slot),
                                          candidate.filename, candidate.line, context_label(candidate.scan_context, candidate.scan_slot));
                ok = false;
            }
        }
        if (!ok) {
            continue;
        }

        for (std::size_t idx = 0; idx < owner_cases->size(); ++idx) {
            TestCaseInfo merged                   = (*owner_cases)[idx];
            const auto   owner_declaration_header = merged.filename;
            merged.filename                       = canonical_metadata[idx].filename;
            merged.line                           = canonical_metadata[idx].line;
            merged.declaration_site_key           = canonical_metadata[idx].declaration_site_key;

            std::vector<std::string> dependency_headers = std::move(merged.registration_headers);
            std::ranges::sort(dependency_headers);
            const auto unique_tail = std::ranges::unique(dependency_headers);
            dependency_headers.erase(unique_tail.begin(), dependency_headers.end());
            merged.registration_headers.clear();
            if (!owner_declaration_header.empty()) {
                merged.registration_headers.push_back(owner_declaration_header);
            }
            for (auto &header : dependency_headers) {
                if (header != owner_declaration_header) {
                    merged.registration_headers.push_back(std::move(header));
                }
            }
            canonical_cases.push_back(std::move(merged));
        }
    }
    if (!ok) {
        return false;
    }

    std::ranges::sort(canonical_cases, {}, &TestCaseInfo::display_name);
    std::ranges::sort(canonical_fixtures, [](const FixtureDeclInfo &lhs, const FixtureDeclInfo &rhs) {
        return std::tie(lhs.qualified_name, lhs.declaration_site_key, lhs.scan_slot) <
               std::tie(rhs.qualified_name, rhs.declaration_site_key, rhs.scan_slot);
    });
    cases    = std::move(canonical_cases);
    fixtures = std::move(canonical_fixtures);
    return true;
}

void merge_duplicate_mocks(std::vector<gentest::codegen::MockClassInfo> &mocks) {
    auto mock_sort_key = [](const gentest::codegen::MockClassInfo &mock) {
        return std::tie(mock.qualified_name, mock.definition_file, mock.definition_module_name, mock.definition_kind);
    };

    std::ranges::sort(mocks, {}, mock_sort_key);

    std::vector<gentest::codegen::MockClassInfo> merged;
    merged.reserve(mocks.size());
    for (auto &mock : mocks) {
        if (merged.empty() || mock_sort_key(merged.back()) != mock_sort_key(mock)) {
            std::ranges::sort(mock.use_files);
            const auto unique_tail = std::ranges::unique(mock.use_files);
            mock.use_files.erase(unique_tail.begin(), unique_tail.end());
            merged.push_back(std::move(mock));
            continue;
        }

        auto &existing = merged.back();
        existing.use_files.insert(existing.use_files.end(), mock.use_files.begin(), mock.use_files.end());
        std::ranges::sort(existing.use_files);
        const auto unique_tail = std::ranges::unique(existing.use_files);
        existing.use_files.erase(unique_tail.begin(), unique_tail.end());
    }

    mocks = std::move(merged);
}

std::vector<std::string> mock_domain_modules_from_context(const gentest::codegen::CollectorOptions &options) {
    std::vector<std::string> modules;
    std::set<std::string>    seen_modules;
    for (const auto &source : options.sources) {
        if (const auto it = options.module_interface_names_by_source.find(source);
            it != options.module_interface_names_by_source.end() && !it->second.empty() && seen_modules.insert(it->second).second) {
            modules.push_back(it->second);
        }
    }
    return modules;
}

[[nodiscard]] bool has_named_module_mock(std::span<const gentest::codegen::MockClassInfo> mocks) {
    for (const auto &mock : mocks) {
        if (mock.definition_kind == gentest::codegen::MockClassInfo::DefinitionKind::NamedModule) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool write_mock_aggregate_module(const gentest::codegen::CollectorOptions &options,
                                               std::span<const std::string>              module_names) {
    if (options.mock_aggregate_module_path.empty()) {
        return true;
    }
    if (options.mock_aggregate_module_name.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --mock-aggregate-module-output requires --mock-aggregate-module-name\n");
        return false;
    }
    if (module_names.empty()) {
        gentest::codegen::log_err("gentest_codegen: mock aggregate module '{}' has no named module DEFS to re-export\n",
                                  options.mock_aggregate_module_name);
        return false;
    }

    if (options.mock_aggregate_module_path.has_parent_path()) {
        std::error_code ec;
        std::filesystem::create_directories(options.mock_aggregate_module_path.parent_path(), ec);
        if (ec) {
            gentest::codegen::log_err("gentest_codegen: failed to create mock aggregate module directory '{}': {}\n",
                                      options.mock_aggregate_module_path.parent_path().string(), ec.message());
            return false;
        }
    }

    std::ofstream out{options.mock_aggregate_module_path, std::ios::binary | std::ios::trunc};
    if (!out) {
        gentest::codegen::log_err("gentest_codegen: failed to open mock aggregate module '{}'\n",
                                  options.mock_aggregate_module_path.string());
        return false;
    }

    out << "// This file is auto-generated by gentest (explicit mocks aggregate module).\n"
           "// Do not edit manually.\n"
           "\n"
           "module;\n"
           "\n"
        << "export module " << options.mock_aggregate_module_name << ";\n"
        << "\n"
           "export import gentest;\n"
           "export import gentest.mock;\n";
    for (const auto &module_name : module_names) {
        if (module_name.empty() || module_name == options.mock_aggregate_module_name) {
            continue;
        }
        out << "export import " << module_name << ";\n";
    }
    out.close();
    if (!out) {
        gentest::codegen::log_err("gentest_codegen: failed to write mock aggregate module '{}'\n",
                                  options.mock_aggregate_module_path.string());
        return false;
    }
    return true;
}

bool validate_manifest_mock_domain_modules(std::span<const gentest::codegen::MockClassInfo> mocks,
                                           std::span<const std::string> manifest_modules, std::string &error) {
    std::set<std::string> seen_modules;
    for (const auto &module_name : manifest_modules) {
        if (module_name.empty()) {
            error = "mock manifest contains an empty mock_output_domain_modules entry";
            return false;
        }
        if (!seen_modules.insert(module_name).second) {
            error = fmt::format("mock manifest contains duplicate mock output domain module '{}'", module_name);
            return false;
        }
    }
    for (const auto &mock : mocks) {
        if (mock.definition_kind != gentest::codegen::MockClassInfo::DefinitionKind::NamedModule) {
            continue;
        }
        if (mock.definition_module_name.empty()) {
            error = fmt::format("mock manifest entry '{}' is named_module but has no definition_module_name", mock.qualified_name);
            return false;
        }
        if (!seen_modules.contains(mock.definition_module_name)) {
            error = fmt::format("mock manifest entry '{}' belongs to module '{}' but mock_output_domain_modules does not list it",
                                mock.qualified_name, mock.definition_module_name);
            return false;
        }
    }
    return true;
}

[[nodiscard]] std::string normalize_dependency_path(std::string_view raw_path) {
    if (raw_path.empty()) {
        return {};
    }

    std::error_code       ec;
    std::filesystem::path path{raw_path};
    if (path.is_relative()) {
        const std::filesystem::path abs = std::filesystem::absolute(path, ec);
        if (!ec) {
            path = abs;
        }
    }
    return path.lexically_normal().generic_string();
}

ModuleSourceShape inspect_module_source_shape(const std::filesystem::path              &path,
                                              const std::vector<std::filesystem::path> &include_search_paths = {},
                                              std::span<const std::string>              command_line         = {}) {
    ModuleSourceShape shape;
    std::ifstream     in(path);
    if (!in) {
        return shape;
    }

    gentest::codegen::scan::ScanStreamState state;
    state.source_path          = path;
    state.source_directory     = path.parent_path();
    state.include_search_paths = gentest::codegen::scan::default_scan_include_search_paths(state.source_directory, include_search_paths);
    populate_scan_macros_from_command_line(state, command_line);

    std::string line;
    std::string pending;
    bool        pending_active = false;
    while (std::getline(in, line)) {
        const auto processed = process_scan_physical_line(line, state);
        if (!processed.is_active_code) {
            continue;
        }

        for (const auto &statement : split_scan_statements(processed.stripped)) {
            if (!pending_active) {
                if (!looks_like_named_module_scan_prefix(statement) && !is_global_module_fragment_scan_line(statement)) {
                    continue;
                }
                pending        = statement;
                pending_active = true;
            } else {
                pending.push_back(' ');
                pending.append(statement);
            }

            if (statement.find(';') == std::string::npos) {
                if (!looks_like_named_module_scan_prefix(pending) && !is_global_module_fragment_scan_line(pending)) {
                    pending.clear();
                    pending_active = false;
                }
                continue;
            }

            if (is_private_module_fragment_scan_line(pending)) {
                shape.has_private_module_fragment = true;
            }

            if (!shape.module_name.has_value()) {
                if (auto module_name = parse_named_module_name_from_scan_line(pending); module_name.has_value()) {
                    const std::string normalized      = normalize_scan_directive_line(pending);
                    shape.exported_module_declaration = llvm::StringRef{normalized}.starts_with("export module ");
                    shape.module_name                 = std::move(module_name);
                }
            }

            pending.clear();
            pending_active = false;
        }
    }
    return shape;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] std::string depfile_path_for_build(const std::filesystem::path &path, const std::filesystem::path &base_dir) {
    std::error_code       ec;
    std::filesystem::path normalized = path;
    if (normalized.is_relative()) {
        const std::filesystem::path abs = std::filesystem::absolute(normalized, ec);
        if (!ec) {
            normalized = abs;
        }
    }
    normalized = normalized.lexically_normal();

    std::filesystem::path base = base_dir;
    if (base.is_relative()) {
        const std::filesystem::path abs = std::filesystem::absolute(base, ec);
        if (!ec) {
            base = abs;
        }
    }
    base = base.lexically_normal();

    const std::filesystem::path rel = normalized.lexically_relative(base);
    if (!rel.empty() && !rel.is_absolute()) {
        return rel.generic_string();
    }
    return normalized.generic_string();
}

void append_depfile_escaped(std::string &out, std::string_view path) {
    for (const char ch : path) {
        // Make-style depfile parsers decode a doubled dollar sign, not a backslash.
        if (ch == '$') {
            out += "$$";
            continue;
        }

        if (ch == ' ' || ch == '\t' || ch == '#' || ch == ':' || ch == '\\') {
            out.push_back('\\');
        }
        out.push_back(ch);
    }
}

[[nodiscard]] std::vector<std::filesystem::path> depfile_targets_for(const CollectorOptions &options) {
    std::vector<std::filesystem::path> targets;
    if (!options.tu_output_dir.empty()) {
        targets.reserve(options.sources.size() * 3 + 3);
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            if (idx < options.header_registration_outputs.size() && !options.header_registration_outputs[idx].empty()) {
                targets.push_back(options.header_registration_outputs[idx]);
            } else if (idx < options.tu_output_headers.size() && !options.tu_output_headers[idx].empty()) {
                targets.push_back(options.tu_output_headers[idx]);
            } else {
                std::filesystem::path header_out = options.tu_output_dir / std::filesystem::path(options.sources[idx]).filename();
                header_out.replace_extension(".h");
                targets.push_back(std::move(header_out));
            }
            // The run classified each source once, with its own compile command; the
            // output validators require an output for every module source.
            if (options.module_interface_sources.contains(options.sources[idx])) {
                if (idx < options.module_registration_outputs.size() && !options.module_registration_outputs[idx].empty()) {
                    targets.push_back(options.module_registration_outputs[idx]);
                } else if (idx < options.module_wrapper_outputs.size() && !options.module_wrapper_outputs[idx].empty()) {
                    targets.push_back(options.module_wrapper_outputs[idx]);
                }
            }
        }
    }
    if (!options.artifact_manifest_path.empty()) {
        targets.push_back(options.artifact_manifest_path);
    }
    if (!options.mock_manifest_output_path.empty()) {
        targets.push_back(options.mock_manifest_output_path);
    }
    if (!options.mock_registry_path.empty()) {
        targets.push_back(options.mock_registry_path);
    }
    if (!options.mock_impl_path.empty()) {
        targets.push_back(options.mock_impl_path);
    }
    if (!options.mock_public_header_path.empty()) {
        targets.push_back(options.mock_public_header_path);
    }
    if (!options.mock_aggregate_module_path.empty()) {
        targets.push_back(options.mock_aggregate_module_path);
    }
    for (const auto &domain : gentest::codegen::build_mock_output_domains(options)) {
        if (!domain.registry_path.empty()) {
            targets.push_back(domain.registry_path);
        }
        if (!domain.impl_path.empty()) {
            targets.push_back(domain.impl_path);
        }
    }
    return targets;
}

[[nodiscard]] bool has_explicit_module_wrapper_output(const CollectorOptions &options, std::size_t idx) {
    return idx < options.module_wrapper_outputs.size() && !options.module_wrapper_outputs[idx].empty();
}

[[nodiscard]] bool has_explicit_module_registration_output(const CollectorOptions &options, std::size_t idx) {
    return idx < options.module_registration_outputs.size() && !options.module_registration_outputs[idx].empty();
}

[[nodiscard]] bool validate_compile_context_ids(const CollectorOptions &options, std::string &error) {
    if (options.compile_context_ids.empty()) {
        return true;
    }
    if (options.compile_context_ids.size() != options.sources.size()) {
        error = fmt::format("expected {} --compile-context-id value(s) for {} input source(s), got {}", options.sources.size(),
                            options.sources.size(), options.compile_context_ids.size());
        return false;
    }
    return true;
}

[[nodiscard]] bool validate_scan_slot_kinds(const CollectorOptions &options, std::string &error) {
    if (options.scan_slot_kinds.empty()) {
        return true;
    }
    if (!options.header_declaration_registration) {
        error = "--input-kind requires --header-registration-output";
        return false;
    }
    if (options.scan_slot_kinds.size() != options.sources.size()) {
        error = fmt::format("expected {} --input-kind value(s) for {} input source(s), got {}", options.sources.size(),
                            options.sources.size(), options.scan_slot_kinds.size());
        return false;
    }
    for (const auto &kind : options.scan_slot_kinds) {
        if (kind != "authored-tu" && kind != "fallback-header") {
            error = fmt::format("unsupported --input-kind '{}'; expected 'source' or 'header'", kind);
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool validate_module_wrapper_outputs(const CollectorOptions &options, std::string &error) {
    if (options.tu_output_dir.empty() || options.module_interface_sources.empty() || !options.module_registration_outputs.empty()) {
        return true;
    }

    for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
        if (!options.module_interface_sources.contains(options.sources[idx])) {
            continue;
        }
        if (has_explicit_module_wrapper_output(options, idx)) {
            continue;
        }
        error = fmt::format("named module source '{}' requires an explicit --module-wrapper-output path", options.sources[idx]);
        return false;
    }
    return true;
}

[[nodiscard]] bool validate_module_registration_outputs(const CollectorOptions &options, std::string &error) {
    if (options.module_registration_outputs.empty()) {
        return true;
    }

    for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
        const auto module_it = options.module_interface_names_by_source.find(options.sources[idx]);
        if (module_it == options.module_interface_names_by_source.end() || module_it->second.empty()) {
            error = fmt::format("module registration input '{}' is not a named module source", options.sources[idx]);
            return false;
        }
        if (!has_explicit_module_registration_output(options, idx)) {
            error = fmt::format("named module source '{}' requires an explicit --module-registration-output path", options.sources[idx]);
            return false;
        }
    }
    return true;
}

struct ArtifactManifestValidationOptions {
    std::filesystem::path                                               manifest;
    std::filesystem::path                                               stamp;
    std::filesystem::path                                               compilation_database;
    std::vector<std::string>                                            expected_sources;
    std::vector<std::string>                                            expected_source_kinds;
    std::vector<std::string>                                            expected_registration_outputs;
    std::vector<std::string>                                            expected_headers;
    std::vector<std::string>                                            expected_compile_context_ids;
    std::vector<std::string>                                            expected_scan_slot_kinds;
    std::vector<std::string>                                            expected_source_registration_outputs;
    std::vector<std::string>                                            expected_modules;
    std::unordered_map<std::string, std::vector<std::filesystem::path>> expected_source_scan_include_dirs;
    std::unordered_map<std::string, std::vector<std::string>>           expected_source_scan_args;
    std::string                                                         expected_include_dir;
    std::string                                                         expected_depfile;
    std::string                                                         expected_target_attachment;
    std::string                                                         expected_artifact_role;
    std::string                                                         expected_compile_as;
    std::optional<bool>                                                 expected_requires_module_scan;
    std::optional<bool>                                                 expected_includes_authored_source;
    std::optional<bool>                                                 expected_replaces_authored_source;
};

struct ArtifactManifestSourceScanContext {
    std::vector<std::filesystem::path> include_dirs;
    std::vector<std::string>           command_line;
};

using ArtifactManifestSourceScanContexts = std::unordered_map<std::string, ArtifactManifestSourceScanContext>;

[[nodiscard]] std::string lower_ascii_copy(std::string_view value) {
    std::string out;
    out.reserve(value.size());
    for (const unsigned char ch : value) {
        out.push_back(static_cast<char>(std::tolower(ch)));
    }
    return out;
}

[[nodiscard]] std::optional<bool> parse_cmake_bool(std::string_view value) {
    const std::string normalized = lower_ascii_copy(value);
    if (normalized == "on" || normalized == "true" || normalized == "1") {
        return true;
    }
    if (normalized == "off" || normalized == "false" || normalized == "0") {
        return false;
    }
    return std::nullopt;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] bool take_cli_value(int argc, const char **argv, int &idx, std::string &out, std::string &error) {
    const std::string_view arg = argv[idx] ? std::string_view{argv[idx]} : std::string_view{};
    if (const auto eq = arg.find('='); eq != std::string_view::npos) {
        out = std::string{arg.substr(eq + 1)};
        return true;
    }
    if (idx + 1 >= argc) {
        error = fmt::format("option '{}' requires a value", arg);
        return false;
    }
    ++idx;
    out = argv[idx] ? std::string{argv[idx]} : std::string{};
    return true;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
[[nodiscard]] bool take_separate_cli_value(int argc, const char **argv, int &idx, std::string_view option, std::string &out,
                                           std::string &error) {
    if (idx + 1 >= argc) {
        error = fmt::format("option '{}' requires a value", option);
        return false;
    }
    ++idx;
    out = argv[idx] ? std::string{argv[idx]} : std::string{};
    return true;
}

[[nodiscard]] bool parse_artifact_manifest_validation_args(int argc, const char **argv, ArtifactManifestValidationOptions &options,
                                                           std::string &error) {
    auto parse_string_option = [&](std::string &target, int &idx) -> bool {
        std::string value;
        if (!take_cli_value(argc, argv, idx, value, error)) {
            return false;
        }
        target = std::move(value);
        return true;
    };
    auto parse_path_option = [&](std::filesystem::path &target, int &idx) -> bool {
        std::string value;
        if (!take_cli_value(argc, argv, idx, value, error)) {
            return false;
        }
        target = std::filesystem::path{value};
        return true;
    };
    auto parse_list_option = [&](std::vector<std::string> &target, int &idx) -> bool {
        std::string value;
        if (!take_cli_value(argc, argv, idx, value, error)) {
            return false;
        }
        target.push_back(std::move(value));
        return true;
    };
    auto parse_bool_option = [&](std::optional<bool> &target, int &idx) -> bool {
        std::string value;
        if (!take_cli_value(argc, argv, idx, value, error)) {
            return false;
        }
        target = parse_cmake_bool(value);
        if (!target.has_value()) {
            error = fmt::format("invalid CMake boolean spelling '{}'; expected ON/OFF/TRUE/FALSE/1/0", value);
            return false;
        }
        return true;
    };
    auto parse_source_scan_include_dir_option = [&](int &idx, std::string_view raw_arg) -> bool {
        std::string source;
        std::string include_dir;
        if (const auto eq = raw_arg.find('='); eq != std::string_view::npos) {
            source = std::string{raw_arg.substr(eq + 1)};
        } else if (!take_separate_cli_value(argc, argv, idx, "--expected-source-scan-include-dir", source, error)) {
            return false;
        }
        if (!take_separate_cli_value(argc, argv, idx, "--expected-source-scan-include-dir", include_dir, error)) {
            return false;
        }
        options.expected_source_scan_include_dirs[source].emplace_back(include_dir);
        return true;
    };
    auto parse_source_scan_arg_option = [&](int &idx, std::string_view raw_arg) -> bool {
        std::string source;
        std::string scan_arg;
        if (const auto eq = raw_arg.find('='); eq != std::string_view::npos) {
            source = std::string{raw_arg.substr(eq + 1)};
        } else if (!take_separate_cli_value(argc, argv, idx, "--expected-source-scan-arg", source, error)) {
            return false;
        }
        if (!take_separate_cli_value(argc, argv, idx, "--expected-source-scan-arg", scan_arg, error)) {
            return false;
        }
        options.expected_source_scan_args[source].push_back(std::move(scan_arg));
        return true;
    };

    for (int idx = 1; idx < argc; ++idx) {
        const std::string_view raw_arg = argv[idx] ? std::string_view{argv[idx]} : std::string_view{};
        const std::string_view arg     = raw_arg.substr(0, raw_arg.find('='));
        if (arg == "--manifest") {
            if (!parse_path_option(options.manifest, idx)) {
                return false;
            }
        } else if (arg == "--stamp") {
            if (!parse_path_option(options.stamp, idx)) {
                return false;
            }
        } else if (arg == "--compdb") {
            if (!parse_path_option(options.compilation_database, idx)) {
                return false;
            }
        } else if (arg == "--expected-source") {
            if (!parse_list_option(options.expected_sources, idx)) {
                return false;
            }
        } else if (arg == "--expected-source-kind") {
            if (!parse_list_option(options.expected_source_kinds, idx)) {
                return false;
            }
        } else if (arg == "--expected-registration-output") {
            if (!parse_list_option(options.expected_registration_outputs, idx)) {
                return false;
            }
        } else if (arg == "--expected-header") {
            if (!parse_list_option(options.expected_headers, idx)) {
                return false;
            }
        } else if (arg == "--expected-compile-context-id") {
            if (!parse_list_option(options.expected_compile_context_ids, idx)) {
                return false;
            }
        } else if (arg == "--expected-scan-slot-kind") {
            if (!parse_list_option(options.expected_scan_slot_kinds, idx)) {
                return false;
            }
        } else if (arg == "--expected-source-registration-output") {
            if (!parse_list_option(options.expected_source_registration_outputs, idx)) {
                return false;
            }
        } else if (arg == "--expected-module") {
            if (!parse_list_option(options.expected_modules, idx)) {
                return false;
            }
        } else if (arg == "--expected-source-scan-include-dir") {
            if (!parse_source_scan_include_dir_option(idx, raw_arg)) {
                return false;
            }
        } else if (arg == "--expected-source-scan-arg") {
            if (!parse_source_scan_arg_option(idx, raw_arg)) {
                return false;
            }
        } else if (arg == "--expected-include-dir") {
            if (!parse_string_option(options.expected_include_dir, idx)) {
                return false;
            }
        } else if (arg == "--expected-depfile") {
            if (!parse_string_option(options.expected_depfile, idx)) {
                return false;
            }
        } else if (arg == "--expected-target-attachment") {
            if (!parse_string_option(options.expected_target_attachment, idx)) {
                return false;
            }
        } else if (arg == "--expected-artifact-role") {
            if (!parse_string_option(options.expected_artifact_role, idx)) {
                return false;
            }
        } else if (arg == "--expected-compile-as") {
            if (!parse_string_option(options.expected_compile_as, idx)) {
                return false;
            }
        } else if (arg == "--expected-requires-module-scan") {
            if (!parse_bool_option(options.expected_requires_module_scan, idx)) {
                return false;
            }
        } else if (arg == "--expected-includes-authored-source") {
            if (!parse_bool_option(options.expected_includes_authored_source, idx)) {
                return false;
            }
        } else if (arg == "--expected-replaces-authored-source") {
            if (!parse_bool_option(options.expected_replaces_authored_source, idx)) {
                return false;
            }
        } else {
            error = fmt::format("unknown validate-artifact-manifest option '{}'", raw_arg);
            return false;
        }
    }

    if (options.manifest.empty()) {
        error = "--manifest is required";
        return false;
    }
    for (const auto &[name, value] : {
             std::pair{"--expected-depfile", std::string_view{options.expected_depfile}},
             std::pair{"--expected-target-attachment", std::string_view{options.expected_target_attachment}},
             std::pair{"--expected-artifact-role", std::string_view{options.expected_artifact_role}},
             std::pair{"--expected-compile-as", std::string_view{options.expected_compile_as}},
         }) {
        if (value.empty()) {
            error = fmt::format("{} is required", name);
            return false;
        }
    }
    if (options.expected_compile_as != "cxx-header-declaration-registration" && options.expected_include_dir.empty()) {
        error = "--expected-include-dir is required";
        return false;
    }
    if (!options.expected_requires_module_scan.has_value()) {
        error = "--expected-requires-module-scan is required";
        return false;
    }
    return true;
}

[[nodiscard]] bool validate_expected_list_count(std::string_view name, std::span<const std::string> values, std::size_t expected_count,
                                                std::string &error) {
    if (values.size() != expected_count) {
        error = fmt::format("{} has {} entries, expected {}", name, values.size(), expected_count);
        return false;
    }
    return true;
}

[[nodiscard]] std::optional<std::string> json_string_field(const llvm::json::Object &object, std::string_view field,
                                                           std::string_view location, std::string &error) {
    const llvm::StringRef field_ref{field.data(), field.size()};
    const auto           *value = object.get(field_ref);
    if (value == nullptr) {
        error = fmt::format("gentest artifact manifest {} is missing required string field '{}'", location, field);
        return std::nullopt;
    }
    if (const auto string_value = value->getAsString()) {
        return string_value->str();
    }
    error = fmt::format("gentest artifact manifest {} field '{}' must be a string", location, field);
    return std::nullopt;
}

[[nodiscard]] std::optional<bool> json_bool_field(const llvm::json::Object &object, std::string_view field, std::string_view location,
                                                  std::string &error) {
    const llvm::StringRef field_ref{field.data(), field.size()};
    const auto           *value = object.get(field_ref);
    if (value == nullptr) {
        error = fmt::format("gentest artifact manifest {} is missing required boolean field '{}'", location, field);
        return std::nullopt;
    }
    if (const auto bool_value = value->getAsBoolean()) {
        return bool_value;
    }
    error = fmt::format("gentest artifact manifest {} field '{}' must be a boolean", location, field);
    return std::nullopt;
}

[[nodiscard]] bool json_null_field(const llvm::json::Object &object, std::string_view field, std::string_view location,
                                   std::string &error) {
    const llvm::StringRef field_ref{field.data(), field.size()};
    const auto           *value = object.get(field_ref);
    if (value == nullptr) {
        error = fmt::format("gentest artifact manifest {} is missing required null field '{}'", location, field);
        return false;
    }
    if (value->getAsNull().has_value()) {
        return true;
    }
    error = fmt::format("gentest artifact manifest {} field '{}' must be null", location, field);
    return false;
}

[[nodiscard]] std::optional<std::string> json_single_string_array_field(const llvm::json::Object &object, std::string_view field,
                                                                        std::string_view location, std::string &error) {
    const llvm::StringRef field_ref{field.data(), field.size()};
    const auto           *array = object.getArray(field_ref);
    if (array == nullptr) {
        error = fmt::format("gentest artifact manifest {} field '{}' must be an array", location, field);
        return std::nullopt;
    }
    if (array->size() != 1) {
        error = fmt::format("gentest artifact manifest {}.{} has {} entries, expected 1", location, field, array->size());
        return std::nullopt;
    }
    if (const auto value = (*array)[0].getAsString()) {
        return value->str();
    }
    error = fmt::format("gentest artifact manifest {}.{}[0] must be a string", location, field);
    return std::nullopt;
}

[[nodiscard]] bool expect_equal(std::string_view location, std::string_view expected, std::string_view actual, std::string &error) {
    if (actual == expected) {
        return true;
    }
    error = fmt::format("gentest artifact manifest {} mismatch: expected '{}', got '{}'", location, expected, actual);
    return false;
}

[[nodiscard]] bool expect_equal(std::string_view location, bool expected, bool actual, std::string &error) {
    if (actual == expected) {
        return true;
    }
    error = fmt::format("gentest artifact manifest {} mismatch: expected '{}', got '{}'", location, expected ? "true" : "false",
                        actual ? "true" : "false");
    return false;
}

[[nodiscard]] bool is_sha256_fingerprint(std::string_view value) {
    constexpr std::string_view prefix{"sha256:"};
    return value.size() == prefix.size() + 64 && value.starts_with(prefix) &&
           std::ranges::all_of(value.substr(prefix.size()), [](unsigned char ch) { return std::isxdigit(ch) != 0; });
}

[[nodiscard]] bool validate_source_manifest_entry(const llvm::json::Object &source, const ArtifactManifestValidationOptions &options,
                                                  std::size_t idx, std::string &error) {
    const std::string location    = fmt::format("sources[{}]", idx);
    const auto        source_path = json_string_field(source, "source", location, error);
    if (!source_path || !expect_equal(fmt::format("{}.source", location), options.expected_sources[idx], *source_path, error)) {
        return false;
    }
    const auto source_kind = json_string_field(source, "kind", location, error);
    if (!source_kind || !expect_equal(fmt::format("{}.kind", location), options.expected_source_kinds[idx], *source_kind, error)) {
        return false;
    }
    const auto context_id = json_string_field(source, "compile_context_id", location, error);
    if (!context_id ||
        !expect_equal(fmt::format("{}.compile_context_id", location), options.expected_compile_context_ids[idx], *context_id, error)) {
        return false;
    }
    const bool additive_header_registration = options.expected_compile_as == "cxx-header-declaration-registration";
    if (additive_header_registration) {
        const auto scan_source = json_string_field(source, "scan_source", location, error);
        if (!scan_source || !expect_equal(fmt::format("{}.scan_source", location), options.expected_sources[idx], *scan_source, error)) {
            return false;
        }
        const auto scan_slot_kind = json_string_field(source, "scan_slot_kind", location, error);
        if (!scan_slot_kind ||
            !expect_equal(fmt::format("{}.scan_slot_kind", location), options.expected_scan_slot_kinds[idx], *scan_slot_kind, error)) {
            return false;
        }
        const auto fingerprint = json_string_field(source, "compile_context_fingerprint", location, error);
        if (!fingerprint) {
            return false;
        }
        if (!is_sha256_fingerprint(*fingerprint)) {
            error = fmt::format("gentest artifact manifest {}.compile_context_fingerprint must be a sha256 fingerprint", location);
            return false;
        }
    }
    if (!options.expected_source_registration_outputs.empty()) {
        const auto registration_output = json_string_field(source, "registration_output", location, error);
        if (!registration_output || !expect_equal(fmt::format("{}.registration_output", location),
                                                  options.expected_source_registration_outputs[idx], *registration_output, error)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool validate_additive_manifest_entry_pair(const llvm::json::Object &source, const llvm::json::Object &artifact,
                                                         const ArtifactManifestValidationOptions &options, std::size_t idx,
                                                         std::string &error) {
    if (options.expected_compile_as != "cxx-header-declaration-registration") {
        return true;
    }
    const std::string source_location    = fmt::format("sources[{}]", idx);
    const std::string artifact_location  = fmt::format("artifacts[{}]", idx);
    const auto        source_fingerprint = json_string_field(source, "compile_context_fingerprint", source_location, error);
    if (!source_fingerprint) {
        return false;
    }
    const auto artifact_fingerprint = json_string_field(artifact, "compile_context_fingerprint", artifact_location, error);
    return artifact_fingerprint && expect_equal(fmt::format("{}.compile_context_fingerprint", artifact_location), *source_fingerprint,
                                                *artifact_fingerprint, error);
}

[[nodiscard]] bool validate_artifact_manifest_entry(const llvm::json::Object &artifact, const ArtifactManifestValidationOptions &options,
                                                    std::size_t idx, std::string &error) {
    const std::string location = fmt::format("artifacts[{}]", idx);
    const auto        path     = json_string_field(artifact, "path", location, error);
    if (!path || !expect_equal(fmt::format("{}.path", location), options.expected_registration_outputs[idx], *path, error)) {
        return false;
    }
    const auto role = json_string_field(artifact, "role", location, error);
    if (!role || !expect_equal(fmt::format("{}.role", location), options.expected_artifact_role, *role, error)) {
        return false;
    }
    const auto compile_as = json_string_field(artifact, "compile_as", location, error);
    if (!compile_as || !expect_equal(fmt::format("{}.compile_as", location), options.expected_compile_as, *compile_as, error)) {
        return false;
    }

    const auto owner_source = json_string_field(artifact, "owner_source", location, error);
    if (!owner_source || !expect_equal(fmt::format("{}.owner_source", location), options.expected_sources[idx], *owner_source, error)) {
        return false;
    }

    const auto target_attachment = json_string_field(artifact, "target_attachment", location, error);
    if (!target_attachment ||
        !expect_equal(fmt::format("{}.target_attachment", location), options.expected_target_attachment, *target_attachment, error)) {
        return false;
    }
    const auto context_id = json_string_field(artifact, "compile_context_id", location, error);
    if (!context_id ||
        !expect_equal(fmt::format("{}.compile_context_id", location), options.expected_compile_context_ids[idx], *context_id, error)) {
        return false;
    }
    if (!options.expected_requires_module_scan.has_value()) {
        error = "--expected-requires-module-scan is required";
        return false;
    }
    const bool expected_requires_module_scan = options.expected_requires_module_scan.value_or(false);
    const auto requires_module_scan          = json_bool_field(artifact, "requires_module_scan", location, error);
    if (!requires_module_scan ||
        !expect_equal(fmt::format("{}.requires_module_scan", location), expected_requires_module_scan, *requires_module_scan, error)) {
        return false;
    }
    const bool additive_header_registration = options.expected_compile_as == "cxx-header-declaration-registration";
    if (options.expected_includes_authored_source.has_value()) {
        const bool expected_includes_authored_source = options.expected_includes_authored_source.value_or(false);
        const auto includes_authored_source          = json_bool_field(artifact, "includes_authored_source", location, error);
        if (!includes_authored_source || !expect_equal(fmt::format("{}.includes_authored_source", location),
                                                       expected_includes_authored_source, *includes_authored_source, error)) {
            return false;
        }
    }
    if (options.expected_replaces_authored_source.has_value()) {
        const bool expected_replaces_authored_source = options.expected_replaces_authored_source.value_or(false);
        const auto replaces_authored_source          = json_bool_field(artifact, "replaces_authored_source", location, error);
        if (!replaces_authored_source || !expect_equal(fmt::format("{}.replaces_authored_source", location),
                                                       expected_replaces_authored_source, *replaces_authored_source, error)) {
            return false;
        }
    }

    if (!additive_header_registration) {
        const auto generated_header = json_single_string_array_field(artifact, "generated_headers", location, error);
        if (!generated_header ||
            !expect_equal(fmt::format("{}.generated_headers[0]", location), options.expected_headers[idx], *generated_header, error)) {
            return false;
        }
        const auto generated_include_dir = json_single_string_array_field(artifact, "generated_include_dirs", location, error);
        if (!generated_include_dir || !expect_equal(fmt::format("{}.generated_include_dirs[0]", location), options.expected_include_dir,
                                                    *generated_include_dir, error)) {
            return false;
        }
    }
    const auto depfile = json_string_field(artifact, "depfile", location, error);
    if (!depfile || !expect_equal(fmt::format("{}.depfile", location), options.expected_depfile, *depfile, error)) {
        return false;
    }
    return true;
}

[[nodiscard]] bool build_artifact_manifest_source_scan_contexts(const ArtifactManifestValidationOptions &options,
                                                                ArtifactManifestSourceScanContexts &contexts, std::string &error) {
    if (options.compilation_database.empty()) {
        return true;
    }

    std::string db_error;
    auto        database = clang::tooling::CompilationDatabase::loadFromDirectory(options.compilation_database.string(), db_error);
    if (!database) {
        error = fmt::format("failed to load compilation database at '{}': {}", options.compilation_database.string(), db_error);
        return false;
    }

    std::unordered_map<std::string, std::vector<clang::tooling::CompileCommand>> commands_by_file;
    for (const auto &command : database->getAllCompileCommands()) {
        const std::string key = normalize_compdb_lookup_path(command.Filename, command.Directory);
        if (!key.empty()) {
            commands_by_file[key].push_back(command);
        }
    }

    for (std::size_t idx = 0; idx < options.expected_sources.size(); ++idx) {
        const auto                                 &source = options.expected_sources[idx];
        std::vector<clang::tooling::CompileCommand> commands;
        const auto                                  source_key = normalize_compdb_lookup_path(source, {});
        if (const auto direct_it = commands_by_file.find(source_key); direct_it != commands_by_file.end()) {
            commands = direct_it->second;
        }
        if (commands.empty()) {
            commands = database->getCompileCommands(source);
        }
        if (commands.empty()) {
            error = fmt::format("compilation database '{}' has no command for expected source '{}'", options.compilation_database.string(),
                                source);
            return false;
        }

        for (auto &command : commands) {
            command.CommandLine = expand_compile_command_response_files(command.CommandLine, command.Directory, true);
        }

        ArtifactManifestSourceScanContext context;
        context.include_dirs = scan_include_search_paths_from_compile_commands(commands, std::filesystem::path{source});
        context.command_line = commands.front().CommandLine;

        const auto insert_scan_arg = [&] {
            if (context.command_line.empty()) {
                return context.command_line.begin();
            }
            return std::next(context.command_line.begin());
        };
        if (const auto include_dirs_it = options.expected_source_scan_include_dirs.find(source);
            include_dirs_it != options.expected_source_scan_include_dirs.end()) {
            for (const auto &include_dir : include_dirs_it->second) {
                gentest::codegen::scan::append_unique_scan_path(context.include_dirs, include_dir);
            }
        }
        if (const auto scan_args_it = options.expected_source_scan_args.find(source);
            scan_args_it != options.expected_source_scan_args.end()) {
            context.command_line.insert(insert_scan_arg(), scan_args_it->second.begin(), scan_args_it->second.end());
        }

        contexts[source] = std::move(context);
    }

    return true;
}

[[nodiscard]] bool validate_module_manifest_entry_pair(const llvm::json::Object &source, const llvm::json::Object &artifact,
                                                       const ArtifactManifestValidationOptions &options, std::size_t idx,
                                                       const ArtifactManifestSourceScanContexts &source_scan_contexts, std::string &error) {
    if (options.expected_source_kinds[idx] == "cxx-header-declaration-registration") {
        return true;
    }

    const std::string source_location   = fmt::format("sources[{}]", idx);
    const std::string artifact_location = fmt::format("artifacts[{}]", idx);
    const auto        source_module     = json_string_field(source, "module", source_location, error);
    if (!source_module) {
        return false;
    }
    if (source_module->empty()) {
        error = fmt::format("gentest artifact manifest {}.module must not be empty", source_location);
        return false;
    }
    std::vector<std::filesystem::path> include_dirs;
    std::vector<std::string>           scan_args;
    if (const auto context_it = source_scan_contexts.find(options.expected_sources[idx]); context_it != source_scan_contexts.end()) {
        include_dirs = context_it->second.include_dirs;
        scan_args    = context_it->second.command_line;
    } else {
        if (const auto include_dirs_it = options.expected_source_scan_include_dirs.find(options.expected_sources[idx]);
            include_dirs_it != options.expected_source_scan_include_dirs.end()) {
            include_dirs = include_dirs_it->second;
        }
        if (const auto scan_args_it = options.expected_source_scan_args.find(options.expected_sources[idx]);
            scan_args_it != options.expected_source_scan_args.end()) {
            scan_args = scan_args_it->second;
        }
    }
    const auto discovered_module =
        named_module_name_from_source_file(std::filesystem::path{options.expected_sources[idx]}, include_dirs, scan_args);
    if (!discovered_module.has_value()) {
        error = fmt::format("gentest artifact manifest {}.module could not be checked because source '{}' has no named module declaration",
                            source_location, options.expected_sources[idx]);
        return false;
    }
    if (!expect_equal(fmt::format("{}.module", source_location), *discovered_module, *source_module, error)) {
        return false;
    }
    if (!json_null_field(source, "partition", source_location, error)) {
        return false;
    }

    std::string_view expected_module = *discovered_module;
    if (!options.expected_modules.empty()) {
        expected_module = options.expected_modules[idx];
        if (!expect_equal(fmt::format("{}.expected_module", source_location), expected_module, *discovered_module, error)) {
            return false;
        }
    }

    const auto artifact_module = json_string_field(artifact, "module", artifact_location, error);
    if (!artifact_module || !expect_equal(fmt::format("{}.module", artifact_location), expected_module, *artifact_module, error)) {
        return false;
    }
    if (options.expected_compile_as == "cxx-module-importer-registration") {
        const auto imported_module = json_single_string_array_field(artifact, "imports", artifact_location, error);
        if (!imported_module || !expect_equal(fmt::format("{}.imports[0]", artifact_location), expected_module, *imported_module, error)) {
            return false;
        }
    }
    return true;
}

[[nodiscard]] bool touch_validation_stamp(const std::filesystem::path &stamp, std::string &error) {
    if (stamp.empty()) {
        return true;
    }
    std::error_code ec;
    if (stamp.has_parent_path()) {
        std::filesystem::create_directories(stamp.parent_path(), ec);
        if (ec) {
            error = fmt::format("failed to create artifact manifest validation stamp directory '{}': {}", stamp.parent_path().string(),
                                ec.message());
            return false;
        }
    }
    {
        std::ofstream out{stamp, std::ios::app};
        if (!out) {
            error = fmt::format("failed to touch gentest artifact manifest validation stamp '{}'", stamp.string());
            return false;
        }
    }
    std::filesystem::last_write_time(stamp, std::filesystem::file_time_type::clock::now(), ec);
    if (ec) {
        error = fmt::format("failed to update gentest artifact manifest validation stamp '{}': {}", stamp.string(), ec.message());
        return false;
    }
    return true;
}

[[nodiscard]] bool validate_artifact_manifest(const ArtifactManifestValidationOptions &options, std::string &error) {
    const std::size_t expected_count = options.expected_sources.size();
    for (const auto &[name, values] : {
             std::pair{std::string_view{"--expected-source-kind"}, std::span<const std::string>{options.expected_source_kinds}},
             std::pair{std::string_view{"--expected-registration-output"},
                       std::span<const std::string>{options.expected_registration_outputs}},
             std::pair{std::string_view{"--expected-compile-context-id"},
                       std::span<const std::string>{options.expected_compile_context_ids}},
         }) {
        if (!validate_expected_list_count(name, values, expected_count, error)) {
            return false;
        }
    }
    if (options.expected_compile_as != "cxx-header-declaration-registration" &&
        !validate_expected_list_count("--expected-header", options.expected_headers, expected_count, error)) {
        return false;
    }
    if (options.expected_compile_as == "cxx-header-declaration-registration" &&
        !validate_expected_list_count("--expected-scan-slot-kind", options.expected_scan_slot_kinds, expected_count, error)) {
        return false;
    }
    if (!options.expected_source_registration_outputs.empty() &&
        !validate_expected_list_count("--expected-source-registration-output", options.expected_source_registration_outputs, expected_count,
                                      error)) {
        return false;
    }
    if (!options.expected_modules.empty() &&
        !validate_expected_list_count("--expected-module", options.expected_modules, expected_count, error)) {
        return false;
    }

    auto buffer_or_error = llvm::MemoryBuffer::getFile(options.manifest.string());
    if (!buffer_or_error) {
        error = fmt::format("gentest artifact manifest '{}' does not exist or cannot be read: {}", options.manifest.string(),
                            buffer_or_error.getError().message());
        return false;
    }
    auto json_or_error = llvm::json::parse((*buffer_or_error)->getBuffer());
    if (!json_or_error) {
        error = fmt::format("failed to parse gentest artifact manifest '{}': {}", options.manifest.string(),
                            llvm::toString(json_or_error.takeError()));
        return false;
    }
    const auto *manifest = json_or_error->getAsObject();
    if (manifest == nullptr) {
        error = fmt::format("gentest artifact manifest '{}' must be a JSON object", options.manifest.string());
        return false;
    }
    const auto schema = json_string_field(*manifest, "schema", "<root>", error);
    if (!schema) {
        error = fmt::format("gentest artifact manifest '{}' is missing or has invalid schema: {}", options.manifest.string(), error);
        return false;
    }
    if (*schema != gentest::codegen::artifact_manifest::kSchema) {
        error = fmt::format("unsupported artifact manifest schema '{}' in '{}' (expected '{}')", *schema, options.manifest.string(),
                            gentest::codegen::artifact_manifest::kSchema);
        return false;
    }

    const auto *sources = manifest->getArray("sources");
    if (sources == nullptr) {
        error = fmt::format("gentest artifact manifest '{}' is missing array field 'sources'", options.manifest.string());
        return false;
    }
    const auto *artifacts = manifest->getArray("artifacts");
    if (artifacts == nullptr) {
        error = fmt::format("gentest artifact manifest '{}' is missing array field 'artifacts'", options.manifest.string());
        return false;
    }
    if (sources->size() != expected_count) {
        error = fmt::format("gentest artifact manifest '{}' has {} source entries, expected {}", options.manifest.string(), sources->size(),
                            expected_count);
        return false;
    }
    if (artifacts->size() != expected_count) {
        error = fmt::format("gentest artifact manifest '{}' has {} artifact entries, expected {}", options.manifest.string(),
                            artifacts->size(), expected_count);
        return false;
    }

    ArtifactManifestSourceScanContexts source_scan_contexts;
    if (!build_artifact_manifest_source_scan_contexts(options, source_scan_contexts, error)) {
        return false;
    }

    for (std::size_t idx = 0; idx < expected_count; ++idx) {
        const auto *source = (*sources)[idx].getAsObject();
        if (source == nullptr) {
            error = fmt::format("gentest artifact manifest sources[{}] must be an object", idx);
            return false;
        }
        if (!validate_source_manifest_entry(*source, options, idx, error)) {
            return false;
        }

        const auto *artifact = (*artifacts)[idx].getAsObject();
        if (artifact == nullptr) {
            error = fmt::format("gentest artifact manifest artifacts[{}] must be an object", idx);
            return false;
        }
        if (!validate_artifact_manifest_entry(*artifact, options, idx, error)) {
            return false;
        }
        if (!validate_additive_manifest_entry_pair(*source, *artifact, options, idx, error)) {
            return false;
        }
        if (!validate_module_manifest_entry_pair(*source, *artifact, options, idx, source_scan_contexts, error)) {
            return false;
        }
    }
    return touch_validation_stamp(options.stamp, error);
}

int run_artifact_manifest_validator(int argc, const char **argv) {
    ArtifactManifestValidationOptions options;
    std::string                       error;
    if (!parse_artifact_manifest_validation_args(argc, argv, options, error) || !validate_artifact_manifest(options, error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", error);
        return 1;
    }
    return 0;
}

[[nodiscard]] std::optional<std::string_view> forced_serial_parse_reason() {
    if (const auto force_serial = get_env_value("GENTEST_CODEGEN_FORCE_SERIAL_PARSE"); force_serial && *force_serial != "0") {
        return std::string_view{"GENTEST_CODEGEN_FORCE_SERIAL_PARSE"};
    }
    return std::nullopt;
}

[[nodiscard]] bool should_log_parse_policy() {
    if (const auto log_policy = get_env_value("GENTEST_CODEGEN_LOG_PARSE_POLICY"); log_policy && *log_policy != "0") {
        return true;
    }
    return false;
}

void prime_llvm_statistics_registry() {
    // TrackingStatistic::RegisterStatistic lazily constructs StatLock/StatInfo
    // on first use. Prime those ManagedStatics on the main thread before any
    // worker parses a TU so TSAN-instrumented Clang builds stay on the normal
    // parallel path instead of racing during lazy registry setup.
    [[maybe_unused]] const auto statistics = llvm::GetStatistics();
}

[[nodiscard]] bool write_depfile(const CollectorOptions &options, const std::vector<std::string> &dependencies) {
    if (!options.depfile_path || options.depfile_path->empty()) {
        return true;
    }

    // Build systems resolve depfile paths from the command's working directory.
    // The compilation database can live elsewhere, including a per-target snapshot.
    const std::filesystem::path              build_dir   = std::filesystem::current_path();
    const std::vector<std::filesystem::path> dep_targets = depfile_targets_for(options);
    if (dep_targets.empty()) {
        return true;
    }

    std::vector<std::string> normalized_deps;
    normalized_deps.reserve(dependencies.size());
    for (const auto &dependency : dependencies) {
        const std::string normalized = normalize_dependency_path(dependency);
        if (!normalized.empty()) {
            normalized_deps.push_back(normalized);
        }
    }
    std::ranges::sort(normalized_deps);
    const auto dep_tail = std::ranges::unique(normalized_deps);
    normalized_deps.erase(dep_tail.begin(), dep_tail.end());

    std::string depfile_text;
    for (const auto &target : dep_targets) {
        append_depfile_escaped(depfile_text, depfile_path_for_build(target, build_dir));
        depfile_text += ' ';
    }
    depfile_text += ':';
    for (const auto &dependency : normalized_deps) {
        depfile_text += ' ';
        append_depfile_escaped(depfile_text, depfile_path_for_build(dependency, build_dir));
    }
    depfile_text += '\n';

    std::error_code      ec;
    llvm::raw_fd_ostream depfile_stream(options.depfile_path->string(), ec, llvm::sys::fs::OF_Text);
    if (ec) {
        gentest::codegen::log_err("gentest_codegen: failed to write depfile '{}': {}\n", options.depfile_path->string(), ec.message());
        return false;
    }
    depfile_stream << depfile_text;
    depfile_stream.close();
    return true;
}

class DependencyRecorder final : public clang::PPCallbacks {
  public:
    DependencyRecorder(clang::SourceManager &source_manager, std::vector<std::string> &dependencies)
        : source_manager_(source_manager), dependencies_(dependencies) {}

    void FileChanged(clang::SourceLocation loc, clang::PPCallbacks::FileChangeReason reason, clang::SrcMgr::CharacteristicKind,
                     clang::FileID) override {
        if (reason != clang::PPCallbacks::FileChangeReason::EnterFile) {
            return;
        }
        record(loc);
    }

  private:
    void record(clang::SourceLocation loc) {
        const clang::SourceLocation file_loc = source_manager_.getFileLoc(loc);
        if (file_loc.isInvalid()) {
            return;
        }

        std::string         resolved;
        const clang::FileID file_id = source_manager_.getFileID(file_loc);
        if (const auto entry_ref = source_manager_.getFileEntryRefForID(file_id)) {
            resolved = entry_ref->getName().str();
        }
        if (resolved.empty()) {
            resolved = source_manager_.getFilename(file_loc).str();
        }

        const std::string normalized = normalize_dependency_path(resolved);
        if (!normalized.empty()) {
            dependencies_.push_back(normalized);
        }
    }

    clang::SourceManager     &source_manager_;
    std::vector<std::string> &dependencies_;
};

class ScopedTraversalASTConsumer final : public clang::SemaConsumer {
  public:
    ScopedTraversalASTConsumer(clang::ast_matchers::MatchFinder &finder, SourceTraversalPolicy policy, MockUsageCollector *mock_collector)
        : finder_(finder), policy_(policy), mock_collector_(mock_collector) {}

    void InitializeSema(clang::Sema &sema) override { sema_ = &sema; }
    void ForgetSema() override { sema_ = nullptr; }

    void HandleTranslationUnit(clang::ASTContext &context) override {
        // Mock discovery needs Sema to instantiate class template
        // specializations and to resolve deferred exception specifications.
        if (mock_collector_ != nullptr) {
            mock_collector_->set_sema(sema_);
        }
        SourceDeclMatcher matcher{finder_, context, policy_};
        for (clang::Decl *decl : context.getTranslationUnitDecl()->decls()) {
            matcher.match(decl);
        }
        if (mock_collector_ != nullptr) {
            mock_collector_->set_sema(nullptr);
        }
    }

  private:
    clang::ast_matchers::MatchFinder &finder_;
    SourceTraversalPolicy             policy_;
    MockUsageCollector               *mock_collector_ = nullptr;
    clang::Sema                      *sema_           = nullptr;
};

void register_codegen_matchers(MatchFinder &finder, TestCaseCollector &test_collector, FixtureDeclCollector &fixture_collector,
                               MockUsageCollector *mock_collector, bool discover_tests) {
    if (discover_tests) {
        finder.addMatcher(traverse(TK_IgnoreUnlessSpelledInSource, functionDecl(unless(isImplicit()))).bind("gentest.func"),
                          &test_collector);
        finder.addMatcher(
            traverse(TK_IgnoreUnlessSpelledInSource, cxxRecordDecl(isDefinition(), unless(isImplicit()))).bind("gentest.fixture"),
            &fixture_collector);
    }
    if (mock_collector != nullptr) {
        register_mock_matchers(finder, *mock_collector);
    }
}

class MatchFinderAction final : public clang::ASTFrontendAction {
  public:
    MatchFinderAction(clang::ast_matchers::MatchFinder &finder, std::vector<std::string> &dependencies, bool allow_includes,
                      bool allow_mock_includes, bool fallback_header, MockUsageCollector *mock_collector,
                      gentest::codegen::DiscoveryCache *cache = nullptr)
        : finder_(finder), dependencies_(dependencies), allow_includes_(allow_includes), allow_mock_includes_(allow_mock_includes),
          fallback_header_(fallback_header), mock_collector_(mock_collector), cache_(cache) {}

    bool PrepareToExecuteAction(clang::CompilerInstance &compiler) override {
        if (fallback_header_) {
            gentest::codegen::prepare_header_input(compiler);
        }
        return true;
    }

    std::unique_ptr<clang::ASTConsumer> CreateASTConsumer(clang::CompilerInstance &compiler, llvm::StringRef input_file) override {
        // Parse bodies normally: skipping them invents unused-private-field
        // diagnostics and hides real errors. Discovery remains source-scoped
        // by ScopedTraversalASTConsumer, independently of semantic analysis.
        if (cache_)
            cache_->observe(compiler);
        compiler.getPreprocessor().addPPCallbacks(std::make_unique<DependencyRecorder>(compiler.getSourceManager(), dependencies_));
        const std::string normalized = normalize_dependency_path(input_file.str());
        if (!normalized.empty()) {
            dependencies_.push_back(normalized);
        }
        return std::make_unique<ScopedTraversalASTConsumer>(
            finder_, SourceTraversalPolicy{.allow_includes = allow_includes_, .allow_mock_includes = allow_mock_includes_},
            mock_collector_);
    }

  private:
    clang::ast_matchers::MatchFinder &finder_;
    std::vector<std::string>         &dependencies_;
    bool                              allow_includes_      = false;
    bool                              allow_mock_includes_ = false;
    bool                              fallback_header_     = false;
    MockUsageCollector               *mock_collector_      = nullptr;
    gentest::codegen::DiscoveryCache *cache_;
};

class MatchFinderActionFactory final : public clang::tooling::FrontendActionFactory {
  public:
    MatchFinderActionFactory(clang::ast_matchers::MatchFinder &finder, std::vector<std::string> &dependencies, bool allow_includes,
                             bool allow_mock_includes, bool fallback_header, MockUsageCollector *mock_collector,
                             gentest::codegen::DiscoveryCache *cache = nullptr)
        : finder_(finder), dependencies_(dependencies), allow_includes_(allow_includes), allow_mock_includes_(allow_mock_includes),
          fallback_header_(fallback_header), mock_collector_(mock_collector), cache_(cache) {}

    std::unique_ptr<clang::FrontendAction> create() override {
        return std::make_unique<MatchFinderAction>(finder_, dependencies_, allow_includes_, allow_mock_includes_, fallback_header_,
                                                   mock_collector_, cache_);
    }

  private:
    clang::ast_matchers::MatchFinder &finder_;
    std::vector<std::string>         &dependencies_;
    bool                              allow_includes_      = false;
    bool                              allow_mock_includes_ = false;
    bool                              fallback_header_     = false;
    MockUsageCollector               *mock_collector_      = nullptr;
    gentest::codegen::DiscoveryCache *cache_;
};

// MSVC cl.exe's module mapping flags that take their value as a separate argument, as spelled in
// CMake's exported compile_commands.json and .modmap files.
bool is_msvc_module_mapping_value_flag(std::string_view arg) {
    return arg == "-ifcOutput" || arg == "/ifcOutput" || arg == "-reference" || arg == "/reference" || arg == "-headerUnit:angle" ||
           arg == "/headerUnit:angle" || arg == "-headerUnit:quote" || arg == "/headerUnit:quote";
}

// MSVC cl.exe's module mapping flags: the valueless BMI-emission flags plus the value-taking ones.
bool is_msvc_module_mapping_flag(std::string_view arg) {
    return is_msvc_module_mapping_value_flag(arg) || arg == "-interface" || arg == "/interface" || arg == "-internalPartition" ||
           arg == "/internalPartition";
}

// GNU-style module and dependency-scanning flags that build systems emit with their value as a
// separate argument, but which clang's option table does not know in that spelling: the bare flag is
// an unknown argument and its value is classified as an input. LLVM's
// InterpolatingCompilationDatabase therefore drops the value when it borrows a command for a file
// absent from the database, leaving the flag orphaned in front of the following flag.
bool is_separate_value_module_flag(std::string_view arg) {
    return arg == "-fmodule-mapper" || arg == "-fdeps-format" || arg == "-fdeps-file" || arg == "-fdeps-target" || arg == "-fmodule-file" ||
           arg == "-fprebuilt-module-path" || arg == "-fconcepts-diagnostics-depth";
}

// True when a token can be a separate-value flag's value. In GNU driver mode '-' is the only option
// prefix, so a token starting with it is the following flag rather than an orphaned flag's value.
// Unlike the MSVC spellings, a leading '/' must be accepted: it starts an absolute POSIX path.
bool can_be_separate_flag_value(std::string_view next) { return !next.empty() && next.front() != '-'; }

bool should_strip_compdb_arg(std::string_view arg, bool preserve_module_mapping_args = false) {
    // CMake's experimental C++ modules support (and some GCC-based toolchains)
    // can inject GCC-only module/dependency scanning flags into compile commands.
    // Clang (which is embedded in our clang-tooling binary) rejects these.
    const bool is_build_system_dependency_scan_arg = arg.starts_with("-fmodule-mapper=") || arg.starts_with("-fdeps-format=") ||
                                                     arg.starts_with("-fdeps-file=") || arg.starts_with("-fdeps-target=");
    const bool is_module_mapping_arg               = arg.starts_with("-fmodule-file=") || arg.starts_with("-fprebuilt-module-path=") ||
                                                     (arg.starts_with('@') && arg.find(".modmap") != std::string_view::npos);
    // CMake also emits MSVC cl.exe's proprietary BMI-emission flags ("/interface", spelled with a
    // single dash in the exported compile_commands.json) for module compile commands. clang-cl does
    // not understand them; it silently drops the flag but leaves "-ifcOutput"'s path argument as a
    // stray positional source, which then collides with the existing single-file "/Fo" output flag.
    // They control BMI/object emission we don't need for scanning, so strip them unconditionally.
    return arg == "-fmodules-ts" || arg == "-fmodule-header" || arg == "-fmodule-only" || is_build_system_dependency_scan_arg ||
           (!preserve_module_mapping_args && is_module_mapping_arg) || arg == "-fconcepts-diagnostics-depth" ||
           arg.starts_with("-fconcepts-diagnostics-depth=") || is_msvc_module_mapping_flag(arg) ||
           // -Werror (and variants) are useful for real builds but make codegen brittle, because
           // warnings (unknown attributes/options) would abort parsing.
           arg == "-Werror" || arg.starts_with("-Werror=") || arg == "-pedantic-errors";
}

std::optional<std::string_view> joined_msvc_source_arg_path(std::string_view arg) {
    if (arg.size() <= 3 || arg.front() != '/') {
        return std::nullopt;
    }
    if (std::tolower(static_cast<unsigned char>(arg[1])) != 't') {
        return std::nullopt;
    }
    const char source_kind = static_cast<char>(std::tolower(static_cast<unsigned char>(arg[2])));
    if (source_kind != 'p' && source_kind != 'c') {
        return std::nullopt;
    }
    if (arg[3] == '-') {
        return std::nullopt;
    }
    return arg.substr(3);
}

bool is_msvc_source_mode_arg(std::string_view arg) {
    const llvm::StringRef ref{arg};
    return ref.equals_insensitive("/TP") || ref.equals_insensitive("/Tc") || ref.equals_insensitive("/TP-") ||
           ref.equals_insensitive("/Tc-") || joined_msvc_source_arg_path(arg).has_value();
}

std::string rewrite_joined_msvc_source_arg(std::string_view original_arg, std::string_view path) {
    return fmt::format("{}{}", std::string(original_arg.substr(0, 3)), path);
}

bool has_explicit_cxx_standard_arg(std::span<const std::string> args) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto &arg = args[i];
        if (arg == "-std" || arg == "/std") {
            return i + 1 < args.size();
        }
        if (arg.starts_with("-std=") || arg.starts_with("/std:")) {
            return true;
        }
    }
    return false;
}

bool uses_cl_driver_mode(std::span<const std::string> args) {
    if (args.empty()) {
        return false;
    }
    llvm::SmallVector<const char *, 32> flags;
    for (const auto &arg : args.subspan(1)) {
        flags.push_back(arg.c_str());
    }
    return clang::driver::IsClangCL(clang::driver::getDriverMode(args.front(), flags));
}

// Extensions the clang driver itself maps to a C or C++ header.
bool has_driver_known_header_extension(std::string_view path) {
    std::string extension = std::filesystem::path{std::string(path)}.extension().string();
    std::ranges::transform(extension, extension.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return extension == ".h" || extension == ".hh" || extension == ".hpp" || extension == ".hxx";
}

// Selects the C++ header language for every input of a scan command unless
// the command already names a language.
void force_header_language(clang::tooling::CommandLineArguments &command_line) {
    if (command_line.empty()) {
        return;
    }
    for (const auto &arg : command_line) {
        if (arg == "--") {
            break;
        }
        if (arg.starts_with("-x") || arg == "/TP" || arg == "-TP" || arg == "/TC" || arg == "-TC" || arg.starts_with("/Tp") ||
            arg.starts_with("-Tp") || arg.starts_with("/Tc") || arg.starts_with("-Tc")) {
            return;
        }
    }
    if (uses_cl_driver_mode(command_line)) {
        command_line.insert(command_line.begin() + 1, "/TP");
        return;
    }
    command_line.insert(command_line.begin() + 1, {"-x", "c++-header"});
}

std::string_view default_cxx_standard_arg(std::span<const std::string> args) {
    return uses_cl_driver_mode(args) ? "/std:c++20" : "-std=c++20";
}

std::vector<std::string> read_response_file_arguments(const std::filesystem::path &path) {
    auto buffer = llvm::MemoryBuffer::getFile(path.string());
    if (!buffer) {
        return {};
    }

    llvm::BumpPtrAllocator          allocator;
    llvm::StringSaver               saver(allocator);
    llvm::SmallVector<const char *> argv;
#if defined(_WIN32)
    llvm::cl::TokenizeWindowsCommandLine(buffer.get()->getBuffer(), saver, argv);
#else
    llvm::cl::TokenizeGNUCommandLine(buffer.get()->getBuffer(), saver, argv);
#endif

    std::vector<std::string> args;
    args.reserve(argv.size());
    for (const char *arg : argv) {
        args.emplace_back(arg);
    }
    return args;
}

std::string normalize_compdb_lookup_path(std::string_view path, std::string_view directory = {});

bool is_shell_control_token(std::string_view arg) { return arg == "&&" || arg == "||" || arg == ";" || arg == "|"; }

// CMake appends "&& <cmake> -E cmake_transform_depfile ..." to Ninja custom
// commands that declare a DEPFILE. When that outer command line is re-split by
// something other than a shell, the tail can end up glued onto the last real
// argument. This is the only embedded form recognised: an argument is
// otherwise opaque, because shell operators are ordinary text inside macro
// definitions such as -DEXPR=(1 || 0) or -DGREETING="a && b".
std::optional<std::string> trim_embedded_depfile_transform_tail(std::string_view arg) {
    static constexpr std::string_view kOperator = " && ";
    static constexpr std::string_view kMarker   = " -E cmake_transform_depfile ";
    const auto                        marker    = arg.find(kMarker);
    if (marker == std::string_view::npos) {
        return std::nullopt;
    }
    const auto pos = arg.rfind(kOperator, marker);
    if (pos == std::string_view::npos) {
        return std::nullopt;
    }
    return trim_ascii_copy(arg.substr(0, pos));
}

// Only a whole-token shell operator ends the compile command.
void strip_shell_control_tail(clang::tooling::CommandLineArguments &command_line) {
    for (auto it = command_line.begin(); it != command_line.end(); ++it) {
        if (is_shell_control_token(*it)) {
            command_line.erase(it, command_line.end());
            return;
        }
        if (const auto trimmed = trim_embedded_depfile_transform_tail(*it); trimmed.has_value()) {
            if (trimmed->empty()) {
                command_line.erase(it, command_line.end());
            } else {
                *it = *trimmed;
                command_line.erase(std::next(it), command_line.end());
            }
            return;
        }
    }
}

clang::tooling::CommandLineArguments expand_compile_command_response_files(const clang::tooling::CommandLineArguments &command_line,
                                                                           std::string_view                            working_directory,
                                                                           bool skip_module_map_response_files = true) {
    clang::tooling::CommandLineArguments expanded_command_line;
    expanded_command_line.reserve(command_line.size());
    for (const auto &arg : command_line) {
        const bool is_module_map_response_file = llvm::StringRef{arg}.starts_with("@") && llvm::StringRef{arg}.contains(".modmap");
        if (!llvm::StringRef{arg}.starts_with("@")) {
            expanded_command_line.push_back(arg);
            continue;
        }
        if (skip_module_map_response_files && is_module_map_response_file) {
            expanded_command_line.push_back(arg);
            continue;
        }
        const std::string resolved = normalize_compdb_lookup_path(std::string_view(arg).substr(1), working_directory);
        if (resolved.empty() || !std::filesystem::exists(resolved)) {
            if (is_module_map_response_file) {
                continue;
            }
            expanded_command_line.push_back(arg);
            continue;
        }
        const auto response_args = read_response_file_arguments(resolved);
        if (response_args.empty()) {
            expanded_command_line.push_back(arg);
            continue;
        }
        expanded_command_line.insert(expanded_command_line.end(), response_args.begin(), response_args.end());
    }
    strip_shell_control_tail(expanded_command_line);
    return expanded_command_line;
}

std::filesystem::path resolve_include_search_path(std::string_view raw_path, std::string_view working_directory) {
    if (raw_path.empty()) {
        return {};
    }

    std::filesystem::path path{std::string(raw_path)};
    if (path.is_relative() && !working_directory.empty()) {
        path = std::filesystem::path{std::string(working_directory)} / path;
    }
    return path.lexically_normal();
}

std::vector<std::filesystem::path> scan_include_search_paths_from_compile_command(const clang::tooling::CompileCommand &command,
                                                                                  const std::filesystem::path          &source_path) {
    std::vector<std::filesystem::path> include_dirs;
    const auto expanded_command_line = expand_compile_command_response_files(command.CommandLine, command.Directory);

    auto append_include_dir = [&](std::string_view raw_path) {
        const auto include_dir = resolve_include_search_path(raw_path, command.Directory);
        gentest::codegen::scan::append_unique_scan_path(include_dirs, include_dir);
    };

    bool consume_next = false;
    for (const auto &arg : expanded_command_line) {
        if (consume_next) {
            append_include_dir(arg);
            consume_next = false;
            continue;
        }

        if (arg == "-I" || arg == "-isystem" || arg == "-iquote" || arg == "-idirafter" || arg == "-imsvc" || arg == "/I" ||
            arg == "-external:I" || arg == "/external:I") {
            consume_next = true;
            continue;
        }
        if (llvm::StringRef{arg}.starts_with("-I") && arg.size() > 2) {
            append_include_dir(std::string_view(arg).substr(2));
            continue;
        }
        bool handled_joined = false;
        for (const auto prefix : {std::string_view{"-isystem"}, std::string_view{"-iquote"}, std::string_view{"-idirafter"},
                                  std::string_view{"-imsvc"}, std::string_view{"-external:I"}, std::string_view{"/external:I"}}) {
            if (llvm::StringRef{arg}.starts_with(prefix) && arg.size() > prefix.size()) {
                append_include_dir(std::string_view(arg).substr(prefix.size()));
                handled_joined = true;
                break;
            }
        }
        if (handled_joined) {
            continue;
        }
        if (llvm::StringRef{arg}.starts_with("/I") && arg.size() > 2) {
            append_include_dir(std::string_view(arg).substr(2));
        }
    }

    return gentest::codegen::scan::default_scan_include_search_paths(source_path.parent_path(), include_dirs);
}

std::vector<std::filesystem::path>
scan_include_search_paths_from_compile_commands(const std::vector<clang::tooling::CompileCommand> &commands,
                                                const std::filesystem::path                       &source_path) {
    if (commands.empty()) {
        return gentest::codegen::scan::default_scan_include_search_paths(source_path.parent_path());
    }

    std::vector<std::filesystem::path> include_dirs;
    for (const auto &command : commands) {
        const auto command_paths = scan_include_search_paths_from_compile_command(command, source_path);
        for (const auto &path : command_paths) {
            gentest::codegen::scan::append_unique_scan_path(include_dirs, path);
        }
    }
    return include_dirs;
}

std::vector<std::string> parse_imported_named_modules_from_source(const std::filesystem::path              &path,
                                                                  const std::unordered_set<std::string>    &known_modules,
                                                                  std::string_view                          current_module_name  = {},
                                                                  const std::vector<std::filesystem::path> &include_search_paths = {},
                                                                  std::span<const std::string>              command_line         = {}) {
    const auto        partition_sep = current_module_name.find(':');
    const std::string current_primary_module =
        current_module_name.empty() ? std::string{} : std::string(current_module_name.substr(0, partition_sep));

    std::vector<std::string>        imports;
    std::unordered_set<std::string> seen;
    const bool                      allow_all_named_imports = known_modules.empty();

    auto resolve_scan_include = [&](const std::filesystem::path                        &including_file,
                                    const gentest::codegen::scan::ScanIncludeDirective &include) -> std::optional<std::filesystem::path> {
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
    auto                            scan_file = [&](const auto &self, const std::filesystem::path &scan_path,
                                                    const std::unordered_map<std::string, std::string> &inherited_macros) -> void {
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

        gentest::codegen::scan::ScanStreamState scan_state;
        scan_state.source_path      = scan_path;
        scan_state.source_directory = scan_path.parent_path();
        scan_state.include_search_paths =
            gentest::codegen::scan::default_scan_include_search_paths(scan_state.source_directory, include_search_paths);
        populate_scan_macros_from_command_line(scan_state, command_line);
        scan_state.object_like_macros.insert(inherited_macros.begin(), inherited_macros.end());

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
                        self(self, *resolved, scan_state.object_like_macros);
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
                if ((allow_all_named_imports || known_modules.contains(*import_name)) && seen.insert(*import_name).second) {
                    imports.push_back(*import_name);
                }
            }
        }
    };

    scan_file(scan_file, path, {});
    return imports;
}

std::optional<std::string> build_normalized_module_source_overlay(const std::filesystem::path              &path,
                                                                  const std::vector<std::filesystem::path> &include_search_paths = {},
                                                                  std::span<const std::string>              command_line         = {}) {
    if (!named_module_name_from_source_file(path, include_search_paths, command_line).has_value()) {
        return std::nullopt;
    }

    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }

    std::string original{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    if (in.bad()) {
        return std::nullopt;
    }

    std::string normalized = normalize_scan_module_preamble_source(original);
    if (normalized == original) {
        return std::nullopt;
    }
    return normalized;
}

std::optional<std::filesystem::path> resolve_wrapped_source_from_codegen_shim(const std::filesystem::path &path) {
    if (path.filename().string().find(".gentest.cpp") == std::string::npos) {
        return std::nullopt;
    }

    std::ifstream in(path);
    if (!in) {
        return std::nullopt;
    }

    std::string line;
    bool        in_block_comment = false;
    while (std::getline(in, line)) {
        const auto header = parse_include_header_from_scan_line(strip_comments_for_line_scan(line, in_block_comment));
        if (!header.has_value()) {
            continue;
        }
        return (path.parent_path() / *header).lexically_normal();
    }
    return std::nullopt;
}

bool source_contains_codegen_markers(const std::filesystem::path &path) {
    std::ifstream in(path);
    if (!in) {
        return true;
    }

    std::string line;
    bool        in_block_comment = false;
    while (std::getline(in, line)) {
        const auto stripped = strip_comments_for_line_scan(line, in_block_comment);
        // This only decides whether a wrapped main.cpp can be skipped.  It
        // must err on the side of parsing: standard attributes permit
        // whitespace around both `using` and the namespace separator.
        if ((stripped.find("[[") != std::string::npos && stripped.find("gentest") != std::string::npos) ||
            stripped.find("GENTEST_MOCK") != std::string::npos || stripped.find("gentest::mock") != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool source_has_active_include_directives(const std::filesystem::path &path, std::span<const std::string> command_line,
                                          const std::vector<std::filesystem::path> &include_search_paths) {
    std::ifstream in(path);
    if (!in) {
        return true;
    }

    gentest::codegen::scan::ScanStreamState scan_state;
    scan_state.source_path      = path;
    scan_state.source_directory = path.parent_path();
    scan_state.include_search_paths =
        gentest::codegen::scan::default_scan_include_search_paths(scan_state.source_directory, include_search_paths);
    populate_scan_macros_from_command_line(scan_state, command_line);

    std::string line;
    while (std::getline(in, line)) {
        const bool branch_active_before = scan_state.current_branch_active;
        const auto processed            = process_scan_physical_line(line, scan_state);
        if (processed.is_preprocessor && branch_active_before) {
            if (parse_include_header_from_scan_line(line).has_value()) {
                return true;
            }
        }
        if (!processed.is_active_code) {
            continue;
        }
        if (parse_include_header_from_scan_line(processed.stripped).has_value()) {
            return true;
        }
    }
    return false;
}

std::string sanitize_module_filename(std::string value) {
    for (auto &ch : value) {
        const bool ok = (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9') || ch == '_';
        if (!ok) {
            ch = '_';
        }
    }
    if (value.empty()) {
        return "module";
    }
    return value;
}

std::vector<std::filesystem::path> candidate_external_module_interface_paths(const std::filesystem::path &include_dir,
                                                                             std::string_view             module_name) {
    std::vector<std::filesystem::path> candidates;
    if (include_dir.empty() || module_name.empty()) {
        return candidates;
    }

    const std::string module_name_str{module_name};
    std::string       path_style_name = module_name_str;
    std::ranges::replace(path_style_name, '.', std::filesystem::path::preferred_separator);
    std::ranges::replace(path_style_name, ':', std::filesystem::path::preferred_separator);

    const auto        primary_end = module_name.find_first_of(".:");
    const std::string primary_module =
        primary_end == std::string_view::npos ? module_name_str : std::string(module_name.substr(0, primary_end));

    static constexpr std::array<std::string_view, 8> module_extensions = {".cppm", ".ixx", ".mxx", ".ccm", ".cxxm", ".cpp", ".cc", ".cxx"};
    candidates.reserve(module_extensions.size() * 3);
    for (const auto ext : module_extensions) {
        candidates.push_back(include_dir / (module_name_str + std::string(ext)));
        auto path_style_candidate = include_dir / path_style_name;
        path_style_candidate.replace_extension(std::string(ext));
        candidates.push_back(std::move(path_style_candidate));
        if (!primary_module.empty()) {
            candidates.push_back(include_dir / primary_module / (module_name_str + std::string(ext)));
        }
    }
    return candidates;
}

std::uint64_t stable_fnv1a64(std::string_view value) {
    std::uint64_t hash = 1469598103934665603ull;
    for (const unsigned char ch : value) {
        hash ^= static_cast<std::uint64_t>(ch);
        hash *= 1099511628211ull;
    }
    return hash;
}

std::string stable_hash_hex(std::string_view value) { return fmt::format("{:016x}", stable_fnv1a64(value)); }

std::optional<std::string> get_env_value(std::string_view name) {
    std::string name_str{name};
#if defined(_WIN32)
    char  *env_value = nullptr;
    size_t env_len   = 0;
    if (_dupenv_s(&env_value, &env_len, name_str.c_str()) != 0 || env_value == nullptr) {
        return std::nullopt;
    }
    std::string value{env_value};
    std::free(env_value);
    if (value.empty()) {
        return std::nullopt;
    }
    return value;
#else
    const char *env_value = std::getenv(name_str.c_str());
    if (env_value == nullptr || *env_value == '\0') {
        return std::nullopt;
    }
    return std::string{env_value};
#endif
}

bool should_log_scan_deps_decisions() { return get_env_value("GENTEST_CODEGEN_LOG_SCAN_DEPS").has_value(); }

bool should_log_module_import_resolution() { return get_env_value("GENTEST_CODEGEN_LOG_MODULE_IMPORTS").has_value(); }

std::string basename_without_extension(std::string_view path) {
    if (path.empty()) {
        return {};
    }
    return std::filesystem::path{path}.filename().replace_extension().string();
}

bool source_requires_explicit_module_language_mode(std::string_view path) {
    std::string ext = std::filesystem::path{std::string(path)}.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    return ext == ".ixx" || ext == ".mxx" || ext == ".cppm" || ext == ".ccm" || ext == ".cxxm";
}

bool is_cxx_source_input_path(std::string_view path) {
    if (path.empty() || path.starts_with('-') || path.starts_with('@')) {
        return false;
    }
    if (path.starts_with('/') && path.find('/', 1) == std::string_view::npos && path.find('\\', 1) == std::string_view::npos) {
        return false;
    }
    std::string ext = std::filesystem::path{std::string(path)}.extension().string();
    std::ranges::transform(ext, ext.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
    static constexpr std::array<std::string_view, 15> source_extensions = {".c",  ".cc",   ".cp",  ".cpp",  ".cxx",  ".c++", ".m",  ".mm",
                                                                           ".cu", ".cppm", ".ccm", ".cxxm", ".c++m", ".ixx", ".mxx"};
    return std::ranges::find(source_extensions, ext) != source_extensions.end();
}

std::string resolve_program_invocation_path(std::string_view program) {
    if (program.empty()) {
        return {};
    }
    const std::filesystem::path path{std::string(program)};
    if (path.is_absolute() || program.find('/') != std::string_view::npos || program.find('\\') != std::string_view::npos) {
        return path.string();
    }
    if (auto resolved = llvm::sys::findProgramByName(std::string(program)); resolved) {
        return *resolved;
    }
    return std::string(program);
}

std::optional<MockBackend> parse_mock_backend(std::string_view raw_value) {
    const std::string value = gentest::codegen::scan::to_lower_ascii_copy(gentest::codegen::scan::trim_ascii_view(raw_value));
    if (value == "gentest") {
        return MockBackend::Gentest;
    }
    if (value == "gmock") {
        return MockBackend::GMock;
    }
    if (value == "trompeloeil") {
        return MockBackend::Trompeloeil;
    }
    return std::nullopt;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::optional<std::string> find_option_value(std::span<const std::string> args, std::string_view option, std::string_view joined_prefix) {
    for (std::size_t i = 0; i < args.size(); ++i) {
        const auto &arg = args[i];
        if (arg == option) {
            if (i + 1 < args.size()) {
                return args[i + 1];
            }
            return std::nullopt;
        }
        if (!joined_prefix.empty() && llvm::StringRef{arg}.starts_with(joined_prefix)) {
            return arg.substr(joined_prefix.size());
        }
    }
    return std::nullopt;
}

bool has_numeric_suffix_after(std::string_view text, std::string_view prefix);

std::optional<std::string> infer_compiler_from_resource_dir(std::string_view compiler_name, std::string_view resource_dir) {
    if (compiler_name.empty() || resource_dir.empty()) {
        return std::nullopt;
    }
    const std::filesystem::path resource_path{std::string(resource_dir)};
    if (resource_path.filename().empty() || resource_path.parent_path().filename() != "clang" ||
        resource_path.parent_path().parent_path().filename() != "lib") {
        return std::nullopt;
    }

    const std::filesystem::path install_root = resource_path.parent_path().parent_path().parent_path();
    std::vector<std::string>    candidate_names;
    auto                        append_candidate = [&](std::string name) {
        if (!name.empty() && std::ranges::find(candidate_names, name) == candidate_names.end()) {
            candidate_names.push_back(std::move(name));
        }
    };

    const std::string compiler_basename = basename_without_extension(compiler_name);
    const bool compiler_is_clang_like = compiler_basename == "clang" || compiler_basename == "clang++" || compiler_basename == "clang-cl" ||
                                        has_numeric_suffix_after(compiler_basename, "clang-") ||
                                        has_numeric_suffix_after(compiler_basename, "clang++-");
    if (compiler_is_clang_like) {
        append_candidate(std::filesystem::path(std::string(compiler_name)).filename().string());
    } else {
#if defined(_WIN32)
        if (compiler_basename == "cl") {
            append_candidate("clang-cl.exe");
        }
        append_candidate("clang++.exe");
        append_candidate("clang.exe");
        append_candidate("clang-cl.exe");
#else
        append_candidate("clang++");
        append_candidate("clang");
#endif
    }

    for (const auto &candidate_name : candidate_names) {
        const std::filesystem::path candidate = install_root / "bin" / candidate_name;
        if (std::filesystem::exists(candidate)) {
            return candidate.string();
        }
    }
    return std::nullopt;
}

struct ScanDepsPreparedCommand {
    std::string                          source_file;
    std::string                          output_file;
    std::string                          working_directory;
    clang::tooling::CommandLineArguments command_line;

    auto operator<=>(const ScanDepsPreparedCommand &) const = default;
};

struct ScanDepsSourceInfo {
    std::vector<std::string> file_deps;
    std::string              provided_module_name;
    std::vector<std::string> named_module_deps;
    std::vector<std::string> module_file_args;
};

using ScanDepsInfoBySource = std::unordered_map<std::string, ScanDepsSourceInfo>;

std::optional<std::string> extract_clang_version_suffix(std::string_view compiler_path) {
    const std::string name = basename_without_extension(compiler_path);
    for (const std::string_view prefix : {std::string_view{"clang++-"}, std::string_view{"clang-"}, std::string_view{"clang-cl-"}}) {
        if (llvm::StringRef{name}.starts_with(prefix)) {
            std::string suffix = name.substr(prefix.size());
            if (!suffix.empty()) {
                return suffix;
            }
        }
    }
    return std::nullopt;
}

bool has_numeric_suffix_after(std::string_view text, std::string_view prefix) {
    if (!llvm::StringRef{text}.starts_with(prefix)) {
        return false;
    }
    const auto suffix = std::string_view{text}.substr(prefix.size());
    return !suffix.empty() && std::ranges::all_of(suffix, [](unsigned char ch) { return std::isdigit(ch) != 0; });
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::string resolve_clang_scan_deps_executable(std::string_view explicit_path, std::string_view compiler_path) {
    auto try_candidate = [](const std::filesystem::path &candidate) -> std::string {
        std::error_code ec;
        if (!candidate.empty() && std::filesystem::exists(candidate, ec) && !std::filesystem::is_directory(candidate, ec)) {
            return candidate.string();
        }
#if defined(_WIN32)
        if (!candidate.empty() && candidate.extension().empty()) {
            const auto exe_candidate = candidate.string() + ".exe";
            if (std::filesystem::exists(exe_candidate, ec) && !std::filesystem::is_directory(exe_candidate, ec)) {
                return exe_candidate;
            }
        }
#endif
        return {};
    };

    if (!explicit_path.empty()) {
        const std::string resolved = resolve_program_invocation_path(explicit_path);
        if (!resolved.empty()) {
            const auto        resolved_path = std::filesystem::path(resolved);
            const std::string direct        = try_candidate(resolved_path);
            if (!direct.empty()) {
                return direct;
            }
        }
        return {};
    }

    std::vector<std::string> candidates;
    if (const auto version_suffix = extract_clang_version_suffix(compiler_path); version_suffix.has_value()) {
        candidates.push_back(fmt::format("clang-scan-deps-{}", *version_suffix));
    }
    candidates.emplace_back("clang-scan-deps");

    const std::filesystem::path compiler{std::string(compiler_path)};
    for (const auto &candidate : candidates) {
        if (const std::string sibling = try_candidate(compiler.parent_path() / candidate); !sibling.empty()) {
            return sibling;
        }
        if (auto found = llvm::sys::findProgramByName(candidate)) {
            return *found;
        }
    }

    return {};
}

std::vector<std::string> collect_scan_deps_string_array(const llvm::json::Object &obj, llvm::StringRef key) {
    std::vector<std::string> values;
    const auto              *array = obj.getArray(key);
    if (!array) {
        return values;
    }
    values.reserve(array->size());
    for (const auto &entry : *array) {
        if (const auto value = entry.getAsString(); value.has_value()) {
            values.emplace_back(value->str());
        }
    }
    return values;
}

std::vector<std::string> collect_module_file_args_from_command_line(std::span<const std::string> command_line) {
    std::vector<std::string> args;
    bool                     consume_module_file          = false;
    bool                     consume_prebuilt_module_path = false;
    for (const auto &arg : command_line) {
        // The pending flag's value may be gone: clang does not know the two-token spelling, so LLVM's
        // InterpolatingCompilationDatabase classifies the value as an input and drops it when it
        // borrows a command. Splicing the next token in regardless would fabricate a bogus
        // "-fmodule-file=<following flag>" and forward it into every later parse command, so fall
        // through and re-evaluate the token when it cannot be a value.
        if (consume_module_file) {
            consume_module_file = false;
            if (can_be_separate_flag_value(arg)) {
                args.push_back(std::string("-fmodule-file=") + arg);
                continue;
            }
        }
        if (consume_prebuilt_module_path) {
            consume_prebuilt_module_path = false;
            if (can_be_separate_flag_value(arg)) {
                args.push_back(std::string("-fprebuilt-module-path=") + arg);
                continue;
            }
        }
        if (arg == "-fmodule-file") {
            consume_module_file = true;
            continue;
        }
        if (arg == "-fprebuilt-module-path") {
            consume_prebuilt_module_path = true;
            continue;
        }
        if (llvm::StringRef{arg}.starts_with("-fmodule-file=") || llvm::StringRef{arg}.starts_with("-fprebuilt-module-path=")) {
            args.push_back(arg);
        }
    }
    return args;
}

std::vector<std::string> collect_module_file_args_from_scan_deps_command(const llvm::json::Object &command_obj) {
    std::vector<std::string> raw_args;
    const auto              *command_line = command_obj.getArray("command-line");
    if (!command_line) {
        return raw_args;
    }
    raw_args.reserve(command_line->size());
    for (const auto &entry : *command_line) {
        const auto arg = entry.getAsString();
        if (arg.has_value()) {
            raw_args.emplace_back(arg->str());
        }
    }
    return collect_module_file_args_from_command_line(raw_args);
}

std::optional<std::string_view> named_module_from_module_file_arg(std::string_view arg) {
    if (!llvm::StringRef{arg}.starts_with("-fmodule-file=")) {
        return std::nullopt;
    }
    std::string_view rest = arg.substr(std::string_view{"-fmodule-file="}.size());
    const auto       eq   = rest.find('=');
    if (eq == std::string_view::npos || eq == 0) {
        return std::nullopt;
    }
    return rest.substr(0, eq);
}

std::vector<std::string> normalize_module_file_args(std::vector<std::string> args) {
    std::unordered_map<std::string, std::string> latest_module_file_args_by_name;
    std::vector<std::string>                     module_file_arg_order;
    std::unordered_set<std::string>              seen_passthrough_args;
    std::vector<std::string>                     normalized_args;
    normalized_args.reserve(args.size());

    for (auto &arg : args) {
        if (const auto module_name = named_module_from_module_file_arg(arg); module_name.has_value()) {
            const std::string module_name_str{*module_name};
            if (!latest_module_file_args_by_name.contains(module_name_str)) {
                module_file_arg_order.push_back(module_name_str);
            }
            latest_module_file_args_by_name[module_name_str] = std::move(arg);
            continue;
        }
        if (seen_passthrough_args.insert(arg).second) {
            normalized_args.push_back(std::move(arg));
        }
    }

    for (const auto &module_name : module_file_arg_order) {
        normalized_args.push_back(std::move(latest_module_file_args_by_name[module_name]));
    }
    return normalized_args;
}

std::optional<ScanDepsInfoBySource> run_clang_scan_deps(std::span<const ScanDepsPreparedCommand> prepared_commands,
                                                        std::string_view explicit_scan_deps_path, std::string &error_message) {
    error_message.clear();
    if (prepared_commands.empty()) {
        return ScanDepsInfoBySource{};
    }

    const std::string compiler_path =
        prepared_commands.front().command_line.empty() ? std::string{} : prepared_commands.front().command_line.front();
    const std::string scan_deps_executable = resolve_clang_scan_deps_executable(explicit_scan_deps_path, compiler_path);
    if (scan_deps_executable.empty()) {
        error_message = fmt::format("unable to locate clang-scan-deps for compiler '{}'", compiler_path);
        return std::nullopt;
    }

    llvm::json::Array compdb_entries;
    compdb_entries.reserve(prepared_commands.size());
    for (const auto &prepared : prepared_commands) {
        llvm::json::Array arguments;
        arguments.reserve(prepared.command_line.size());
        for (const auto &arg : prepared.command_line) {
            arguments.emplace_back(arg);
        }

        llvm::json::Object entry{
            {.K = "directory", .V = prepared.working_directory},
            {.K = "file", .V = prepared.source_file},
            {.K = "arguments", .V = std::move(arguments)},
        };
        if (!prepared.output_file.empty()) {
            entry["output"] = prepared.output_file;
        }
        compdb_entries.emplace_back(std::move(entry));
    }

    llvm::SmallString<128> compdb_path_storage;
    int                    compdb_fd = -1;
    if (const auto ec = llvm::sys::fs::createTemporaryFile("gentest_codegen_scan_deps", "json", compdb_fd, compdb_path_storage)) {
        error_message = fmt::format("failed to create temporary compilation database: {}", ec.message());
        return std::nullopt;
    }
    ignore_cleanup_result(llvm::sys::Process::SafelyCloseFileDescriptor(compdb_fd));
    const std::string compdb_path = compdb_path_storage.str().str();

    {
        std::ofstream out(compdb_path, std::ios::binary);
        if (!out) {
            ignore_cleanup_result(llvm::sys::fs::remove(compdb_path));
            error_message = fmt::format("failed to open temporary compilation database '{}'", compdb_path);
            return std::nullopt;
        }
        const llvm::json::Value  value(std::move(compdb_entries));
        std::string              json_text;
        llvm::raw_string_ostream json_stream(json_text);
        json_stream << value;
        json_stream.flush();
        out << json_text;
    }

    llvm::SmallString<128> stdout_path_storage;
    llvm::SmallString<128> stderr_path_storage;
    int                    stdout_fd = -1;
    int                    stderr_fd = -1;
    if (const auto ec = llvm::sys::fs::createTemporaryFile("gentest_codegen_scan_deps_stdout", "json", stdout_fd, stdout_path_storage)) {
        ignore_cleanup_result(llvm::sys::fs::remove(compdb_path));
        error_message = fmt::format("failed to create temporary clang-scan-deps stdout file: {}", ec.message());
        return std::nullopt;
    }
    if (const auto ec = llvm::sys::fs::createTemporaryFile("gentest_codegen_scan_deps_stderr", "txt", stderr_fd, stderr_path_storage)) {
        ignore_cleanup_result(llvm::sys::Process::SafelyCloseFileDescriptor(stdout_fd));
        ignore_cleanup_result(llvm::sys::fs::remove(compdb_path));
        ignore_cleanup_result(llvm::sys::fs::remove(stdout_path_storage.str()));
        error_message = fmt::format("failed to create temporary clang-scan-deps stderr file: {}", ec.message());
        return std::nullopt;
    }
    ignore_cleanup_result(llvm::sys::Process::SafelyCloseFileDescriptor(stdout_fd));
    ignore_cleanup_result(llvm::sys::Process::SafelyCloseFileDescriptor(stderr_fd));

    const std::string stdout_path = stdout_path_storage.str().str();
    const std::string stderr_path = stderr_path_storage.str().str();
    llvm::StringRef   stdout_ref{stdout_path};
    llvm::StringRef   stderr_ref{stderr_path};

    const std::array<llvm::StringRef, 4> scan_deps_args = {
        llvm::StringRef(scan_deps_executable),
        llvm::StringRef("-format=experimental-full"),
        llvm::StringRef("-compilation-database"),
        llvm::StringRef(compdb_path),
    };
    const std::array<std::optional<llvm::StringRef>, 3> redirects = {std::nullopt, stdout_ref, stderr_ref};

    std::string err_msg;
    const int   rc = llvm::sys::ExecuteAndWait(scan_deps_executable, scan_deps_args, std::nullopt, redirects, 0, 0, &err_msg);

    auto read_text_file = [](const std::string &path) -> std::string {
        auto buffer = llvm::MemoryBuffer::getFile(path);
        if (!buffer) {
            return {};
        }
        return (*buffer)->getBuffer().str();
    };

    const std::string stdout_text = read_text_file(stdout_path);
    const std::string stderr_text = read_text_file(stderr_path);
    ignore_cleanup_result(llvm::sys::fs::remove(compdb_path));
    ignore_cleanup_result(llvm::sys::fs::remove(stdout_path));
    ignore_cleanup_result(llvm::sys::fs::remove(stderr_path));

    if (rc != 0) {
        error_message = stderr_text.empty() ? err_msg : stderr_text;
        if (error_message.empty()) {
            error_message = fmt::format("clang-scan-deps exited with {}", rc);
        }
        return std::nullopt;
    }

    auto parsed_json = llvm::json::parse(stdout_text);
    if (!parsed_json) {
        error_message = fmt::format("failed to parse clang-scan-deps output: {}", llvm::toString(parsed_json.takeError()));
        return std::nullopt;
    }

    const auto *root              = parsed_json->getAsObject();
    const auto *translation_units = root ? root->getArray("translation-units") : nullptr;
    if (!translation_units) {
        error_message = "clang-scan-deps output did not contain a 'translation-units' array";
        return std::nullopt;
    }

    ScanDepsInfoBySource results;
    for (const auto &translation_unit_value : *translation_units) {
        const auto *translation_unit = translation_unit_value.getAsObject();
        if (!translation_unit) {
            continue;
        }
        const auto *commands = translation_unit->getArray("commands");
        if (!commands) {
            continue;
        }
        for (const auto &command_value : *commands) {
            const auto *command = command_value.getAsObject();
            if (!command) {
                continue;
            }
            const auto input_file = command->getString("input-file");
            if (!input_file.has_value() || input_file->empty()) {
                continue;
            }

            auto &info = results[normalize_compdb_lookup_path(input_file->str())];
            if (const auto named_module = command->getString("named-module"); named_module.has_value() && !named_module->empty()) {
                info.provided_module_name = named_module->str();
            }

            auto file_deps = collect_scan_deps_string_array(*command, "file-deps");
            info.file_deps.insert(info.file_deps.end(), std::make_move_iterator(file_deps.begin()),
                                  std::make_move_iterator(file_deps.end()));

            auto named_module_deps = collect_scan_deps_string_array(*command, "named-module-deps");
            info.named_module_deps.insert(info.named_module_deps.end(), std::make_move_iterator(named_module_deps.begin()),
                                          std::make_move_iterator(named_module_deps.end()));

            auto module_file_args = collect_module_file_args_from_scan_deps_command(*command);
            info.module_file_args.insert(info.module_file_args.end(), std::make_move_iterator(module_file_args.begin()),
                                         std::make_move_iterator(module_file_args.end()));

            std::ranges::sort(info.named_module_deps);
            const auto dep_tail = std::ranges::unique(info.named_module_deps);
            info.named_module_deps.erase(dep_tail.begin(), dep_tail.end());
            info.module_file_args = normalize_module_file_args(std::move(info.module_file_args));
        }
    }

    return results;
}

std::string normalize_compdb_lookup_path(std::string_view path, std::string_view directory) {
    if (path.empty()) {
        return {};
    }

    std::error_code       ec;
    std::filesystem::path normalized{std::string(path)};
    if (normalized.is_relative() && !directory.empty()) {
        normalized = std::filesystem::path{std::string(directory)} / normalized;
    }
    if (normalized.is_relative()) {
        normalized = std::filesystem::absolute(normalized, ec);
        ec.clear();
    }
    if (auto canon = std::filesystem::weakly_canonical(normalized, ec); !ec) {
        normalized = std::move(canon);
    }
    normalized = normalized.lexically_normal();

    std::string key = normalized.generic_string();
#if defined(_WIN32)
    std::ranges::transform(key, key.begin(), [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
#endif
    return key;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
clang::tooling::CompileCommand retarget_compile_command(clang::tooling::CompileCommand command, std::string_view from_file,
                                                        std::string_view to_file) {
    const std::string from{from_file};
    const std::string to{to_file};
    const std::string normalized_from = normalize_compdb_lookup_path(from, command.Directory);

    command.CommandLine = expand_compile_command_response_files(command.CommandLine, command.Directory);

    command.Filename = to;

    bool replaced = false;
    for (auto &arg : command.CommandLine) {
        if (arg == from || normalize_compdb_lookup_path(arg, command.Directory) == normalized_from) {
            arg      = to;
            replaced = true;
            continue;
        }
        if (const auto joined_source = joined_msvc_source_arg_path(arg);
            joined_source.has_value() && normalize_compdb_lookup_path(*joined_source, command.Directory) == normalized_from) {
            arg      = rewrite_joined_msvc_source_arg(arg, to);
            replaced = true;
        }
    }
    if (!replaced) {
        command.CommandLine.push_back(to);
    }

    // CMake's Ninja C++20-modules dyndep pipeline emits "-fmodule-file=<name>=<path>" (and the
    // equivalent two-token "-fmodule-file <name>=<path>" form) referencing synthetic BMI
    // placeholder paths (e.g. "...@synth_<hash>.dir\<hash>.bmi") that only ninja's own dyndep step
    // resolves at build time; they are never real files in isolation. Retargeting a compile
    // command from one TU onto a different candidate source (as we do above) makes such a
    // placeholder stale in the new context, and forwarding it verbatim leaves an unresolvable path
    // that downstream tools (e.g. clang-scan-deps) mistake for an orphaned positional source. Drop
    // these the same way unresolved ".modmap" response files are already dropped below.
    auto is_stale_module_file_target = [&](std::string_view value) {
        const auto eq = value.find('=');
        if (eq == std::string_view::npos || eq == 0 || eq + 1 == value.size()) {
            return false;
        }
        const std::string resolved = normalize_compdb_lookup_path(value.substr(eq + 1), command.Directory);
        return !resolved.empty() && !std::filesystem::exists(resolved);
    };

    clang::tooling::CommandLineArguments filtered_command_line;
    filtered_command_line.reserve(command.CommandLine.size());
    for (std::size_t i = 0; i < command.CommandLine.size(); ++i) {
        const auto &arg = command.CommandLine[i];
        if (llvm::StringRef{arg}.starts_with("@") && llvm::StringRef{arg}.contains(".modmap")) {
            const std::string resolved = normalize_compdb_lookup_path(std::string_view(arg).substr(1), command.Directory);
            if (!resolved.empty() && !std::filesystem::exists(resolved)) {
                continue;
            }
            filtered_command_line.push_back(arg);
            continue;
        }
        if (arg == "-fmodule-file" || arg == "-fprebuilt-module-path") {
            if (i + 1 < command.CommandLine.size() && is_stale_module_file_target(command.CommandLine[i + 1])) {
                ++i;
                continue;
            }
            filtered_command_line.push_back(arg);
            continue;
        }
        if (llvm::StringRef{arg}.starts_with("-fmodule-file=") || llvm::StringRef{arg}.starts_with("-fprebuilt-module-path=")) {
            const auto prefix_len = arg.find('=') + 1;
            if (is_stale_module_file_target(std::string_view(arg).substr(prefix_len))) {
                continue;
            }
        }
        filtered_command_line.push_back(arg);
    }
    command.CommandLine = std::move(filtered_command_line);
    return command;
}

std::optional<std::size_t> compiler_arg_index_for_resource_dir_probe(const clang::tooling::CommandLineArguments &command_line);

// In CL mode these dash options select the C runtime. GNU uses the same prefixes for dependency output.
[[nodiscard]] bool is_cl_runtime_option(std::string_view argument, bool cl_driver_mode) {
    return cl_driver_mode && (argument == "-MD" || argument == "-MDd" || argument == "-MT" || argument == "-MTd");
}

[[nodiscard]] bool is_compile_output_option(std::string_view argument) {
    return argument == "-o" || argument == "-MF" || argument == "-MT" || argument == "-MQ" || argument == "-MJ" ||
           argument == "--dependency-file" || argument == "/Fo" || argument == "/Fd" || argument == "/Fe";
}

[[nodiscard]] bool is_joined_compile_output_option(std::string_view argument) {
    for (const std::string_view prefix : {"-MF", "-MT", "-MQ", "-MJ", "/Fo", "/Fd", "/Fe"}) {
        if (argument.size() > prefix.size() && argument.starts_with(prefix)) {
            return true;
        }
    }
    return false;
}

[[nodiscard]] bool is_cmake_module_map_response(std::string_view argument) {
    return argument.starts_with('@') && argument.find(".modmap") != std::string_view::npos;
}

[[nodiscard]] std::optional<std::size_t> compile_command_delimiter(const clang::tooling::CommandLineArguments &command_line,
                                                                   std::size_t                                 compiler_index) {
    if (std::ranges::find(command_line, std::string_view{"--"}) == command_line.end()) {
        return std::nullopt;
    }
    // Use the driver grammar: a literal '--' can instead be an option's value
    // (for example, '-include --'), which must remain part of the context.
    llvm::SmallVector<const char *, 32> arguments;
    for (std::size_t idx = compiler_index + 1; idx < command_line.size(); ++idx) {
        arguments.push_back(command_line[idx].c_str());
    }
    unsigned missing_index = 0;
    unsigned missing_count = 0;
    // Option spellings overlap between drivers: cl's -J is a flag, while
    // Flang's -J consumes a value. Match the actual driver's grammar.
    const auto driver_mode = clang::driver::getDriverMode(command_line[compiler_index], arguments);
    const auto visibility  = llvm::opt::Visibility(clang::driver::IsClangCL(driver_mode) ? driver_options::options::CLOption
                                                                                         : driver_options::options::ClangOption);
    const auto parsed      = driver_options::getDriverOptTable().ParseArgs(arguments, missing_index, missing_count, visibility);
    if (missing_count != 0) {
        return std::nullopt;
    }
    for (const auto *argument : parsed) {
        if (argument->getSpelling() == "--" && argument->getOption().getKind() == llvm::opt::Option::RemainingArgsClass) {
            return compiler_index + 1 + argument->getIndex();
        }
    }
    return std::nullopt;
}

[[nodiscard]] std::vector<std::string> normalized_semantic_compile_context(const clang::tooling::CompileCommand &command,
                                                                           std::string_view                      source_file) {
    std::vector<std::string> normalized;
    normalized.reserve(command.CommandLine.size());
    normalized.push_back(fmt::format("directory={}", normalize_compdb_lookup_path(command.Directory)));

    const std::string normalized_source = normalize_compdb_lookup_path(source_file, command.Directory);
    bool              skip_value        = false;
    const std::size_t compiler_index    = compiler_arg_index_for_resource_dir_probe(command.CommandLine).value_or(0);
    const auto        delimiter         = compile_command_delimiter(command.CommandLine, compiler_index);
    const bool        cl_driver_mode    = uses_cl_driver_mode(std::span{command.CommandLine}.subspan(compiler_index));
    for (std::size_t idx = compiler_index + 1; idx < command.CommandLine.size(); ++idx) {
        const std::string_view argument = command.CommandLine[idx];
        if (delimiter && idx >= *delimiter) {
            // The scan rewrites input placement. The separator is not a
            // semantic option; later tokens are operands, even if option-like.
            if (idx != *delimiter && normalize_compdb_lookup_path(argument, command.Directory) != normalized_source) {
                normalized.push_back(fmt::format("operand={}", argument));
            }
            continue;
        }
        if (skip_value) {
            skip_value = false;
            continue;
        }
        if (is_cl_runtime_option(argument, cl_driver_mode)) {
            normalized.emplace_back(argument);
            continue;
        }
        if (is_compile_output_option(argument) || is_msvc_module_mapping_value_flag(argument)) {
            skip_value = true;
            continue;
        }
        if (is_cmake_module_map_response(argument)) {
            // CMake can attach a target module map to an additive generated
            // source even though its paired authored source does not
            // need one. Header-declaration mode rejects active named imports,
            // so this response file is build orchestration rather than part of
            // the semantic scan context.
            continue;
        }
        if (is_joined_compile_output_option(argument) || argument == "-c" || argument == "/c" || argument == "-MD" || argument == "-MMD" ||
            argument == "-MP" || argument == "-fsyntax-only" || should_strip_compdb_arg(argument, true)) {
            continue;
        }
        if (normalize_compdb_lookup_path(argument, command.Directory) == normalized_source) {
            continue;
        }
        if (const auto joined_source = joined_msvc_source_arg_path(argument);
            joined_source.has_value() && normalize_compdb_lookup_path(*joined_source, command.Directory) == normalized_source) {
            continue;
        }
        normalized.emplace_back(argument);
    }
    return normalized;
}

[[nodiscard]] bool adjusted_scan_preserves_semantic_context(const clang::tooling::CompileCommand       &selected_command,
                                                            std::string_view                            selected_source,
                                                            const clang::tooling::CommandLineArguments &adjusted_command_line,
                                                            std::string                                &missing_token) {
    const auto                     selected = normalized_semantic_compile_context(selected_command, selected_source);
    clang::tooling::CompileCommand adjusted_command;
    adjusted_command.Directory   = selected_command.Directory;
    adjusted_command.Filename    = std::string(selected_source);
    adjusted_command.CommandLine = adjusted_command_line;
    const auto adjusted          = normalized_semantic_compile_context(adjusted_command, selected_source);

    auto adjusted_it = adjusted.begin();
    for (const auto &token : selected) {
        adjusted_it = std::find(adjusted_it, adjusted.end(), token);
        if (adjusted_it == adjusted.end()) {
            missing_token = token;
            return false;
        }
        ++adjusted_it;
    }
    return true;
}

[[nodiscard]] std::string semantic_compile_context_fingerprint(const clang::tooling::CompileCommand &command,
                                                               std::string_view                      source_file) {
    const auto   tokens = normalized_semantic_compile_context(command, source_file);
    llvm::SHA256 hasher;
    for (const auto &token : tokens) {
        const std::string size = std::to_string(token.size());
        hasher.update(size);
        hasher.update(llvm::StringRef{"\0", 1});
        hasher.update(token);
        hasher.update(llvm::StringRef{"\0", 1});
    }
    const auto            digest       = hasher.final();
    static constexpr char hex_digits[] = "0123456789abcdef";
    std::string           result       = "sha256:";
    result.reserve(result.size() + digest.size() * 2);
    for (const std::uint8_t byte : digest) {
        result.push_back(hex_digits[byte >> 4U]);
        result.push_back(hex_digits[byte & 0x0FU]);
    }
    return result;
}

bool        has_sysroot_arg(std::span<const std::string> args);
std::string compiler_for_resource_dir_probe(const clang::tooling::CommandLineArguments &command_line,
                                            const std::string                          &default_compiler_path);
bool        is_clang_like_compiler(std::string_view path);

void unwrap_compiler_launcher(clang::tooling::CommandLineArguments &command_line) {
    if (const auto compiler = compiler_arg_index_for_resource_dir_probe(command_line); compiler && *compiler != 0) {
        command_line.erase(command_line.begin(), command_line.begin() + static_cast<std::ptrdiff_t>(*compiler));
        clang::tooling::addTargetAndModeForProgramName(command_line, command_line.front());
    }
}

clang::tooling::CommandLineArguments
build_adjusted_command_line(const clang::tooling::CommandLineArguments &command_line, llvm::StringRef file,
                            const std::function<std::string(const std::string &)> &resource_dir_for_compiler,
                            std::string_view default_compiler_path, std::string_view default_sysroot,
                            std::span<const std::string> extra_args, std::string_view compdb_dir,
                            std::span<const std::string> extra_module_args = {}, std::string_view explicit_host_clang_path = {},
                            std::string_view forced_compiler_path = {}, bool preserve_module_mapping_args = false) {
    clang::tooling::CommandLineArguments sanitized_command_line = command_line;
    strip_shell_control_tail(sanitized_command_line);
    if (std::ranges::find(sanitized_command_line, std::string(kMissingCompdbSyntheticCommandMarker)) != sanitized_command_line.end()) {
        sanitized_command_line.clear();
    }
    const bool use_synthetic_fallback = sanitized_command_line.empty();

    auto has_explicit_language_mode = [](std::span<const std::string> args) {
        for (const auto &arg : args) {
            if (arg == "-x" || arg == "/TP" || arg == "/Tc" || arg == "/TP-" || arg == "/Tc-") {
                return true;
            }
            if (arg.starts_with("-x")) {
                return true;
            }
        }
        return false;
    };
    auto needs_explicit_module_language_mode = [&](std::span<const std::string> args) {
        if (has_explicit_language_mode(args)) {
            return false;
        }
        return source_requires_explicit_module_language_mode(file.str());
    };

    clang::tooling::CommandLineArguments adjusted;
    clang::tooling::CommandLineArguments deferred_system_includes;
    const std::string                    normalized_target = normalize_compdb_lookup_path(file.str(), compdb_dir);
    if (!sanitized_command_line.empty()) {
        unwrap_compiler_launcher(sanitized_command_line);
        const auto       &compiler_arg = sanitized_command_line.front();
        const std::string probed_compiler_path =
            compiler_for_resource_dir_probe(sanitized_command_line, std::string(default_compiler_path));
        const auto compiler_arg_is_explicit_path = [&]() {
            const std::filesystem::path compiler_path{compiler_arg};
            return compiler_path.is_absolute() || compiler_arg.find('/') != std::string::npos ||
                   compiler_arg.find('\\') != std::string::npos;
        };
        auto resolve_clang_compiler_path = [&](std::string_view candidate, bool explicit_path) {
            auto bare_clang_driver_name = [](std::string_view value) {
                const std::string name = std::filesystem::path{std::string(value)}.filename().replace_extension().string();
                return name == "clang" || name == "clang++" || name == "clang-cl";
            };
            auto resolved_default_clang_compiler = [&]() -> std::string {
                if (default_compiler_path.empty()) {
                    return {};
                }
                std::string resolved_default = resolve_program_invocation_path(default_compiler_path);
                if (!resolved_default.empty() && is_clang_like_compiler(resolved_default)) {
                    return resolved_default;
                }
                return {};
            };

            if (!explicit_path && bare_clang_driver_name(candidate)) {
                if (const std::string resolved_default = resolved_default_clang_compiler(); !resolved_default.empty()) {
                    return resolved_default;
                }
            }

            std::string selected = resolve_program_invocation_path(candidate);
            if (!explicit_path && selected == candidate && !default_compiler_path.empty()) {
                if (const std::string resolved_default = resolved_default_clang_compiler(); !resolved_default.empty()) {
                    selected = resolved_default;
                }
            }
            return selected;
        };
        auto select_clang_toolchain_compiler = [&]() {
            if (!explicit_host_clang_path.empty()) {
                return resolve_program_invocation_path(explicit_host_clang_path);
            }

            if (!forced_compiler_path.empty()) {
                const std::filesystem::path forced_path{std::string(forced_compiler_path)};
                const bool                  forced_is_explicit_path = forced_path.is_absolute() ||
                                                                      forced_compiler_path.find('/') != std::string_view::npos ||
                                                                      forced_compiler_path.find('\\') != std::string_view::npos;
                const std::string           resolved_forced = resolve_clang_compiler_path(forced_compiler_path, forced_is_explicit_path);
                if (is_clang_like_compiler(resolved_forced)) {
                    return resolved_forced;
                }
            }

            if (!is_clang_like_compiler(compiler_arg)) {
                return probed_compiler_path.empty() ? resolve_program_invocation_path(compiler_arg) : probed_compiler_path;
            }

            return resolve_clang_compiler_path(compiler_arg, compiler_arg_is_explicit_path());
        };
        const std::string clang_toolchain_compiler = select_clang_toolchain_compiler();
        adjusted.emplace_back(clang_toolchain_compiler.empty() ? compiler_arg : clang_toolchain_compiler);
        const std::string resource_dir =
            resource_dir_for_compiler(clang_toolchain_compiler.empty() ? std::string(default_compiler_path) : clang_toolchain_compiler);
        if (!resource_dir.empty()) {
            adjusted.emplace_back(std::string("-resource-dir=") + resource_dir);
        }
        if (!default_sysroot.empty() && !has_sysroot_arg(sanitized_command_line) && !uses_cl_driver_mode(sanitized_command_line)) {
            adjusted.emplace_back("-isysroot");
            adjusted.emplace_back(default_sysroot);
        }
        // CMake supplies host system paths as fallback arguments. Keep the
        // target's own system include roots ahead of them, especially when an
        // older package also exists in the host's default include directory.
        deferred_system_includes.reserve(extra_args.size());
        for (std::size_t i = 0; i < extra_args.size(); ++i) {
            const auto &arg                     = extra_args[i];
            const bool  separate_system_include = arg == "-isystem" || arg == "-isystem-after";
            if (separate_system_include && i + 1 < extra_args.size()) {
                deferred_system_includes.push_back(arg);
                deferred_system_includes.push_back(extra_args[++i]);
            } else if (arg.starts_with("-isystem") && !separate_system_include) {
                deferred_system_includes.push_back(arg);
            } else {
                adjusted.push_back(arg);
            }
        }
        if (needs_explicit_module_language_mode(sanitized_command_line)) {
            adjusted.emplace_back("-x");
            adjusted.emplace_back("c++-module");
        }
        bool skip_next_arg = false;
        for (std::size_t i = 1; i < sanitized_command_line.size(); ++i) {
            const auto &arg = sanitized_command_line[i];
            if (skip_next_arg) {
                skip_next_arg = false;
                continue;
            }
            if (arg == "--") {
                continue;
            }
            if (is_shell_control_token(arg)) {
                break;
            }
            // None of these flags is a real separate-value clang option: the bare flag is an unknown
            // argument and its value is classified as an input, so LLVM's
            // InterpolatingCompilationDatabase drops the value when it borrows a command for a file
            // absent from the database and leaves the flag orphaned. Consume the next token only when
            // it can actually be the value, or the orphan swallows the following flag and leaks its
            // value as a stray positional source. A value never starts with '-'; a leading '/' is an
            // ordinary absolute POSIX path and must still be consumed.
            if (preserve_module_mapping_args && (arg == "-fmodule-file" || arg == "-fprebuilt-module-path")) {
                // Preserved for the dependency scan, but never in the two-token spelling: clang's
                // option table does not know it, so clang-scan-deps fails the entire scan with
                // "unknown argument: '-fmodule-file'" and then reports the value as a missing input.
                // Emit the joined spelling the option table does accept. An orphaned flag carries no
                // mapping at all, so drop it instead of forwarding a bare unknown argument.
                if (i + 1 < sanitized_command_line.size() && can_be_separate_flag_value(sanitized_command_line[i + 1])) {
                    adjusted.push_back(arg + "=" + sanitized_command_line[i + 1]);
                    skip_next_arg = true;
                }
                continue;
            }
            // The remaining five are stripped in every path; clang has no use for them here.
            if (is_separate_value_module_flag(arg)) {
                if (i + 1 < sanitized_command_line.size() && can_be_separate_flag_value(sanitized_command_line[i + 1])) {
                    skip_next_arg = true;
                }
                continue;
            }
            // MSVC cl.exe's module flags as spelled in CMake's exported compile_commands.json and
            // .modmap files. "-ifcOutput", "-reference", and "-headerUnit:*" take their value as a
            // separate argument. Clang never uses them: in GNU mode they are hard errors, and in MSVC
            // driver mode an orphaned value (once its flag is stripped, or once LLVM's
            // InterpolatingCompilationDatabase has dropped it while borrowing a command for a file
            // absent from the database) becomes a stray positional source that fails with "no such
            // file or directory". Only consume the next token as the value when it is not the
            // following flag: CMake exports the modmap flags dash-spelled, so a '-' prefix always
            // marks an option, and the slash spellings are rejected via
            // is_msvc_module_mapping_flag. A bare '/' prefix must not be treated as an option, or
            // an absolute POSIX value path leaks as a stray positional.
            if (is_msvc_module_mapping_value_flag(arg)) {
                if (i + 1 < sanitized_command_line.size()) {
                    const auto &next = sanitized_command_line[i + 1];
                    if (!next.empty() && next.front() != '-' && !is_msvc_module_mapping_flag(next)) {
                        skip_next_arg = true;
                    }
                }
                continue;
            }
            if (arg.starts_with("-ifcOutput=") || arg.starts_with("/ifcOutput:") || arg.starts_with("-reference=") ||
                arg.starts_with("/reference:") || arg.starts_with("-headerUnit:angle=") || arg.starts_with("/headerUnit:angle:") ||
                arg.starts_with("-headerUnit:quote=") || arg.starts_with("/headerUnit:quote:")) {
                continue;
            }
            if (should_strip_compdb_arg(arg, preserve_module_mapping_args)) {
                continue;
            }
            if (const auto joined_source = joined_msvc_source_arg_path(arg);
                joined_source.has_value() && normalize_compdb_lookup_path(*joined_source, compdb_dir) == normalized_target) {
                adjusted.push_back(rewrite_joined_msvc_source_arg(arg, file.str()));
                continue;
            }
            adjusted.push_back(arg);
        }
    } else {
        gentest::codegen::log_err(
            "gentest_codegen: warning: no compilation database entry for '{}'; using synthetic clang invocation (compdb: '{}')\n",
            file.str(), std::string(compdb_dir));
        adjusted.emplace_back(default_compiler_path);
#if defined(__linux__)
        const bool has_declared_standard_library = std::ranges::any_of(extra_args, [](const std::string &arg) {
            return arg == "-nostdinc++" || arg.starts_with("--gcc-toolchain=") || arg == "--gcc-toolchain";
        });
        if (!has_declared_standard_library) {
            adjusted.emplace_back("--gcc-toolchain=/usr");
        }
#endif
        const std::string resource_dir = resource_dir_for_compiler(std::string(default_compiler_path));
        if (!resource_dir.empty()) {
            adjusted.emplace_back(std::string("-resource-dir=") + resource_dir);
        }
        if (!default_sysroot.empty()) {
            adjusted.emplace_back("-isysroot");
            adjusted.emplace_back(default_sysroot);
        }
        adjusted.insert(adjusted.end(), extra_args.begin(), extra_args.end());
        if (needs_explicit_module_language_mode(sanitized_command_line)) {
            adjusted.emplace_back("-x");
            adjusted.emplace_back("c++-module");
        }
    }

    adjusted.insert(adjusted.end(), deferred_system_includes.begin(), deferred_system_includes.end());
    adjusted.insert(adjusted.end(), extra_module_args.begin(), extra_module_args.end());
    if (use_synthetic_fallback) {
        adjusted.emplace_back(file.str());
    }
    // In MSVC driver mode the cl option parser treats any argument that begins
    // with a recognized option prefix as an option. An absolute POSIX input
    // path is therefore consumed as one: "/Users/..." matches "/U" (with a
    // -Wslash-u-filename warning), "/Include/..." matches "/I" and
    // "/Development/..." matches "/D" with no diagnostic at all, and the driver
    // fails with "error: no input files". This only happens when a cl-style
    // compile command is replayed on a POSIX host; on Windows the paths are
    // "C:\..." and never collide. Move the input to the end behind "--" so the
    // driver always treats it as a positional input.
    //
    // Relocating rather than inserting in place is what makes this work: the
    // input is rarely the final argument. ClangTool's default adjusters append
    // "-fsyntax-only" before this adjuster runs, and extra_module_args are
    // appended above, so both would otherwise sit behind the separator and be
    // demoted to input files themselves. Matching on the emitted argument
    // rather than on `file` keeps the comparison working when the compile
    // database spells the input relative to its directory.
    if (uses_cl_driver_mode(sanitized_command_line)) {
        const auto normalized_file = normalize_compdb_lookup_path(file.str(), "");
        const auto input_it        = std::ranges::find_if(adjusted, [&](const std::string &arg) {
            return arg.starts_with('/') && normalize_compdb_lookup_path(arg, "") == normalized_file;
        });
        if (input_it != adjusted.end()) {
            std::string input_path = std::move(*input_it);
            adjusted.erase(input_it);
            adjusted.emplace_back("--");
            adjusted.emplace_back(std::move(input_path));
        }
    }
    return adjusted;
}

// The precompiled modules of one run. They are rebuilt on every run and only passed to
// this process's own parses, so each run creates a fresh directory and removes it when
// done. Parallel runs from one directory (two targets' mock-inspection steps, say) then
// never share PCM files, and renamed modules or a changed compiler leave nothing behind.
// GENTEST_CODEGEN_KEEP_MODULE_CACHE=1 keeps the directory for inspection.
class ModuleScratchDirectory {
  public:
    ModuleScratchDirectory() = default;
    ~ModuleScratchDirectory() {
        if (!path_.empty() && !keep_) {
            std::error_code ec;
            std::filesystem::remove_all(path_, ec);
        }
    }
    ModuleScratchDirectory(const ModuleScratchDirectory &)            = delete;
    ModuleScratchDirectory &operator=(const ModuleScratchDirectory &) = delete;
    ModuleScratchDirectory(ModuleScratchDirectory &&)                 = delete;
    ModuleScratchDirectory &operator=(ModuleScratchDirectory &&)      = delete;

    // Creates the directory under the run's output directory (the working directory
    // when there is none) on first use; returns an empty path when that fails.
    const std::filesystem::path &get(const CollectorOptions &options) {
        if (!path_.empty() || failed_) {
            return path_;
        }
        std::error_code             ec;
        const std::filesystem::path base =
            std::filesystem::absolute(options.tu_output_dir.empty() ? std::filesystem::current_path() : options.tu_output_dir, ec);
        if (!ec) {
            std::filesystem::create_directories(base, ec);
        }
        llvm::SmallString<256> created;
        if (!ec) {
            ec = llvm::sys::fs::createUniqueDirectory((base / ".gentest_codegen_modules").string(), created);
        }
        if (ec) {
            gentest::codegen::log_err("gentest_codegen: failed to create a module cache directory under '{}': {}\n", base.string(),
                                      ec.message());
            failed_ = true;
            return path_;
        }
        path_                 = std::filesystem::path{std::string(created.str())};
        const auto keep_value = get_env_value("GENTEST_CODEGEN_KEEP_MODULE_CACHE");
        keep_                 = keep_value.has_value() && *keep_value != "0";
        return path_;
    }

  private:
    std::filesystem::path path_;
    bool                  keep_   = false;
    bool                  failed_ = false;
};

// clang-cl collects /clang: and -clang: arguments into a separate GNU argument list.
// Parse both dialects so an output's operand can be separate, joined or interleaved with CL options.
std::set<std::size_t> forwarded_cl_output_indices(std::span<const std::string> command) {
    llvm::SmallVector<const char *, 32> flags;
    for (const auto &arg : command.subspan(1)) {
        flags.push_back(arg.c_str());
    }
    const auto &table         = driver_options::getDriverOptTable();
    unsigned    missing_index = 0;
    unsigned    missing_count = 0;
    const auto  cl_args = table.ParseArgs(flags, missing_index, missing_count, llvm::opt::Visibility(driver_options::options::CLOption));

    llvm::SmallVector<const char *, 16> forwarded;
    llvm::SmallVector<std::size_t, 16>  positions;
    for (const auto *arg : cl_args.filtered(driver_options::options::OPT__SLASH_clang)) {
        forwarded.push_back(arg->getValue());
        positions.push_back(arg->getIndex() + 1U);
    }
    llvm::opt::InputArgList gnu_args(forwarded.begin(), forwarded.end());
    std::set<std::size_t>   outputs;
    for (unsigned i = 0; i < forwarded.size();) {
        const auto start = i;
        const auto arg   = table.ParseOneArg(gnu_args, i, llvm::opt::Visibility(driver_options::options::ClangOption));
        if (!arg) {
            continue;
        }
        namespace opt = driver_options::options;
        switch (arg->getOption().getID()) {
        case opt::OPT_o:
        case opt::OPT_fmodule_output:
        case opt::OPT_fmodule_output_EQ:
        case opt::OPT_MD:
        case opt::OPT_MMD:
        case opt::OPT_MF:
        case opt::OPT_MJ:
        case opt::OPT_MT:
        case opt::OPT_MQ: outputs.insert(positions.begin() + start, positions.begin() + i); break;
        default: break;
        }
    }
    return outputs;
}

clang::tooling::CommandLineArguments build_module_precompile_command(const clang::tooling::CommandLineArguments &adjusted_command_line,
                                                                     std::string_view source_file, std::string_view working_directory,
                                                                     const std::filesystem::path &pcm_path,
                                                                     bool                         treat_as_named_module_source = false) {
    clang::tooling::CommandLineArguments command;
    if (adjusted_command_line.empty()) {
        return command;
    }

    const std::string normalized_source = normalize_compdb_lookup_path(source_file, working_directory);
    auto              is_source_arg     = [&](std::string_view arg) {
        if (normalized_source.empty()) {
            return false;
        }
        if (normalize_compdb_lookup_path(arg, working_directory) == normalized_source) {
            return true;
        }
        if (const auto joined_source = joined_msvc_source_arg_path(arg); joined_source.has_value()) {
            return normalize_compdb_lookup_path(*joined_source, working_directory) == normalized_source;
        }
        return false;
    };
    auto has_explicit_language_mode = [&]() {
        for (std::size_t i = 1; i < adjusted_command_line.size(); ++i) {
            const auto &arg = adjusted_command_line[i];
            if (arg == "-x" || arg == "/TP" || arg == "/Tc" || arg == "/TP-" || arg == "/Tc-") {
                return true;
            }
            if (arg.starts_with("-x")) {
                return true;
            }
        }
        return false;
    };
    const bool force_module_language_mode = treat_as_named_module_source || source_requires_explicit_module_language_mode(source_file);
    auto       needs_explicit_module_language_mode = [&]() {
        if (has_explicit_language_mode()) {
            return false;
        }
        return source_requires_explicit_module_language_mode(source_file);
    };

    command.reserve(adjusted_command_line.size() + 4);
    command.push_back(adjusted_command_line.front());

    const bool cl_driver_mode    = uses_cl_driver_mode(adjusted_command_line);
    const auto forwarded_outputs = cl_driver_mode ? forwarded_cl_output_indices(adjusted_command_line) : std::set<std::size_t>{};
    bool       skip_next_arg     = false;
    for (std::size_t i = 1; i < adjusted_command_line.size(); ++i) {
        const auto &arg = adjusted_command_line[i];
        if (skip_next_arg) {
            skip_next_arg = false;
            continue;
        }
        if (forwarded_outputs.contains(i)) {
            continue;
        }
        if (is_cl_runtime_option(arg, cl_driver_mode)) {
            command.push_back(arg);
            continue;
        }
        if (arg == "-c" || arg == "--precompile" || arg == "/c") {
            continue;
        }
        if (arg == "--") {
            continue;
        }
        if (force_module_language_mode && is_msvc_source_mode_arg(arg)) {
            continue;
        }
        if (force_module_language_mode && arg == "-x" && i + 1 < adjusted_command_line.size()) {
            skip_next_arg = true;
            continue;
        }
        if (force_module_language_mode && arg.starts_with("-x")) {
            continue;
        }
        if (arg == "-o" || arg == "-MF" || arg == "-MT" || arg == "-MQ" || arg == "-MJ" || arg == "-fmodule-output") {
            skip_next_arg = true;
            continue;
        }
        if (arg == "-MD" || arg == "-MMD") {
            continue;
        }
        if (arg == "-Xclang" && i + 1 < adjusted_command_line.size()) {
            const auto &next = adjusted_command_line[i + 1];
            if (next == "-emit-module-interface") {
                skip_next_arg = true;
                continue;
            }
        }
        if (arg.starts_with("-o") || arg.starts_with("-fmodule-output=") || arg.starts_with("/Fo") || arg.starts_with("-MF") ||
            arg.starts_with("-MT") || arg.starts_with("-MQ") || arg.starts_with("-MJ")) {
            continue;
        }
        if (is_source_arg(arg) || is_cxx_source_input_path(arg)) {
            continue;
        }
        command.push_back(arg);
    }

    if (!has_explicit_cxx_standard_arg(adjusted_command_line)) {
        command.emplace_back(default_cxx_standard_arg(adjusted_command_line));
    }
    if (force_module_language_mode || needs_explicit_module_language_mode()) {
        command.emplace_back("-x");
        command.emplace_back("c++-module");
    }
    if (cl_driver_mode && source_file.starts_with('/')) {
        // In cl driver mode an absolute POSIX source path is misparsed as an
        // option (e.g. /Users/... as /U). Emit the output option before "--"
        // so the source path is consumed as a positional input.
        command.emplace_back("--precompile");
        command.emplace_back("-o");
        command.emplace_back(pcm_path.string());
        command.emplace_back("--");
        command.emplace_back(source_file);
    } else {
        command.emplace_back("--precompile");
        command.emplace_back(source_file);
        command.emplace_back("-o");
        command.emplace_back(pcm_path.string());
    }
    return command;
}

// Everything that determines a precompile's result: its working directory and every
// argument except the output path. Two precompiles with the same identity build the same PCM.
std::string precompile_identity(const clang::tooling::CommandLineArguments &command_line, std::string_view working_directory,
                                const std::filesystem::path &pcm_path) {
    const std::string output = pcm_path.string();
    std::string       identity{working_directory};
    for (const auto &arg : command_line) {
        identity.push_back('\0');
        identity += arg == output ? std::string_view{"<output>"} : std::string_view{arg};
    }
    return identity;
}

// Trust only the map of the importer built by this invocation's dependency graph.
// Its exact output must belong to the selected provider, not a sibling target
// compiling the same source with different flags.
std::optional<std::filesystem::path> shared_gentest_bmi(std::string_view mapping, const clang::tooling::CompileCommand &provider) {
    constexpr std::string_view prefix = CLANG_VERSION_STRING ":";
    if (!mapping.starts_with(prefix) || !provider.Output.ends_with(".bmi")) {
        return std::nullopt;
    }

    // Ninja and CMake may spell the same Windows path with different separators.
    constexpr std::string_view  flag = "-fmodule-file=\"gentest=";
    const std::filesystem::path output(provider.Output);
    std::ifstream               input(std::string{mapping.substr(prefix.size())});
    for (std::string line; std::getline(input, line);) {
        if (!line.starts_with(flag) || !line.ends_with('"')) {
            continue;
        }
        const auto mapped = std::string_view(line).substr(flag.size(), line.size() - flag.size() - 1);
        if (std::filesystem::path(mapped) != output) {
            continue;
        }

        auto            path = std::filesystem::path(provider.Directory) / output;
        std::error_code ec;
        if (std::filesystem::is_regular_file(path, ec)) {
            return path;
        }
    }
    return std::nullopt;
}

bool execute_module_precompile(const clang::tooling::CommandLineArguments &command_line, std::string_view module_name,
                               std::string_view source_file, const std::filesystem::path &pcm_path, std::string_view working_directory,
                               std::string_view generator = {}, std::string *snapshot_id = nullptr) {
    if (command_line.empty()) {
        gentest::codegen::log_err("gentest_codegen: failed to precompile '{}' from '{}': empty compiler command\n", module_name,
                                  source_file);
        return false;
    }

    std::error_code ec;
    std::filesystem::create_directories(pcm_path.parent_path(), ec);
    if (ec) {
        gentest::codegen::log_err("gentest_codegen: failed to create module cache directory '{}': {}\n", pcm_path.parent_path().string(),
                                  ec.message());
        return false;
    }

    clang::tooling::CommandLineArguments launch_args     = command_line;
    std::string                          launch_program  = command_line.front();
    std::string                          launch_basename = basename_without_extension(launch_program);
    const bool launch_is_clang_like = launch_basename == "clang" || launch_basename == "clang++" || launch_basename == "clang-cl" ||
                                      has_numeric_suffix_after(launch_basename, "clang-") ||
                                      has_numeric_suffix_after(launch_basename, "clang++-");
    if (!launch_is_clang_like) {
        if (const auto resource_dir = find_option_value(launch_args, "-resource-dir", "-resource-dir="); resource_dir.has_value()) {
            if (const auto inferred = infer_compiler_from_resource_dir(launch_program, *resource_dir); inferred.has_value()) {
                launch_program = *inferred;
            }
        }
    }
    const std::string resolved_path = resolve_program_invocation_path(launch_program);
    launch_basename                 = basename_without_extension(resolved_path);
    launch_args.front()             = resolved_path;

    gentest::codegen::ModuleCache cache;
    if (!generator.empty() && is_clang_like_compiler(resolved_path) && launch_basename != "clang-cl" && !uses_cl_driver_mode(launch_args) &&
        cache.restore(launch_args, working_directory, pcm_path, generator)) {
        if (snapshot_id)
            *snapshot_id = cache.identity();
        if (const auto log = get_env_value("GENTEST_CODEGEN_LOG_PRECOMPILE"); log && *log != "0")
            gentest::codegen::log_err("gentest_codegen: reused precompiled module '{}'\n", module_name);
        return true;
    }

    if (const auto log_precompile = get_env_value("GENTEST_CODEGEN_LOG_PRECOMPILE"); log_precompile && *log_precompile != "0") {
        gentest::codegen::log_err("gentest_codegen: module precompile command for '{}':\n", module_name);
        for (const auto &arg : launch_args) {
            gentest::codegen::log_err("  {}\n", arg);
        }
    }

    std::string     err_msg;
    std::error_code cwd_ec;
    const auto      saved_cwd = std::filesystem::current_path(cwd_ec);
    if (cwd_ec) {
        err_msg = fmt::format("failed to query current working directory: {}", cwd_ec.message());
        gentest::codegen::log_err("gentest_codegen: failed to precompile named module '{}' from '{}': {}\n", module_name, source_file,
                                  err_msg);
        return false;
    }

    const std::filesystem::path temp_pcm_path = std::filesystem::path{pcm_path.string() + ".tmp"};
    std::error_code             remove_ec;
    std::filesystem::remove(pcm_path, remove_ec);
    remove_ec.clear();
    std::filesystem::remove(temp_pcm_path, remove_ec);

    for (std::size_t idx = 0; idx + 1 < launch_args.size(); ++idx) {
        if (launch_args[idx] == "-o" && launch_args[idx + 1] == pcm_path.string()) {
            launch_args[idx + 1] = temp_pcm_path.string();
            break;
        }
    }
    std::vector<llvm::StringRef> llvm_args;
    llvm_args.reserve(launch_args.size());
    for (const auto &arg : launch_args) {
        llvm_args.emplace_back(arg);
    }

    const std::filesystem::path launch_cwd = working_directory.empty() ? saved_cwd : std::filesystem::path{std::string(working_directory)};

    struct AlternatePcmCandidateState {
        std::filesystem::path           path;
        bool                            existed = false;
        std::uintmax_t                  size    = 0;
        std::filesystem::file_time_type write_time{};
    };
    auto capture_candidate_state = [](const std::filesystem::path &candidate_path) {
        AlternatePcmCandidateState state;
        state.path = candidate_path;
        std::error_code status_ec;
        state.existed = std::filesystem::exists(candidate_path, status_ec);
        if (!status_ec && state.existed) {
            std::error_code size_ec;
            std::error_code time_ec;
            state.size       = std::filesystem::file_size(candidate_path, size_ec);
            state.write_time = std::filesystem::last_write_time(candidate_path, time_ec);
            if (size_ec) {
                state.size = 0;
            }
            if (time_ec) {
                state.write_time = {};
            }
        }
        return state;
    };
    // clang-cl (cl driver mode, e.g. for an MSVC-style compile database) ignores -o for
    // --precompile and writes <source stem>.pcm into the working directory instead; the
    // gentest_codegen_msvc_modmap_external_module and _external_include_module_resolution
    // tests cover it. Such a file only counts if this compile created or changed it.
    std::vector<AlternatePcmCandidateState> alternate_pcm_candidates;
    const std::string                       source_stem = std::filesystem::path{std::string(source_file)}.stem().string();
    if (!source_stem.empty()) {
        alternate_pcm_candidates.reserve(2);
        alternate_pcm_candidates.push_back(capture_candidate_state(launch_cwd / (source_stem + ".pcm")));
        alternate_pcm_candidates.push_back(capture_candidate_state(launch_cwd / (source_stem + ".ifc")));
    }

    std::error_code set_cwd_ec;
    std::filesystem::current_path(launch_cwd, set_cwd_ec);
    if (set_cwd_ec) {
        err_msg = fmt::format("failed to change working directory to '{}': {}", launch_cwd.string(), set_cwd_ec.message());
        gentest::codegen::log_err("gentest_codegen: failed to precompile named module '{}' from '{}': {}\n", module_name, source_file,
                                  err_msg);
        return false;
    }

    const int       rc = cache.run(resolved_path, llvm_args, err_msg);
    std::error_code restore_cwd_ec;
    std::filesystem::current_path(saved_cwd, restore_cwd_ec);
    if (restore_cwd_ec) {
        gentest::codegen::log_err("gentest_codegen: warning: failed to restore working directory after precompiling '{}': {}\n",
                                  module_name, restore_cwd_ec.message());
    }
    auto publish_pcm_output = [&](const std::filesystem::path &produced_path) -> bool {
        if (produced_path == pcm_path) {
            return std::filesystem::exists(pcm_path);
        }

        std::error_code move_ec;
        std::filesystem::rename(produced_path, pcm_path, move_ec);
        if (!move_ec && std::filesystem::exists(pcm_path)) {
            return true;
        }

        move_ec.clear();
        std::filesystem::copy_file(produced_path, pcm_path, std::filesystem::copy_options::overwrite_existing, move_ec);
        if (!move_ec && std::filesystem::exists(pcm_path)) {
            std::error_code cleanup_ec;
            std::filesystem::remove(produced_path, cleanup_ec);
            return true;
        }

        return false;
    };
    auto wait_for_pcm_output = [&]() -> std::optional<std::filesystem::path> {
        auto candidate_is_fresh = [&](const AlternatePcmCandidateState &before) {
            std::error_code exists_ec;
            const bool      now_exists = std::filesystem::exists(before.path, exists_ec);
            if (exists_ec || !now_exists) {
                return false;
            }

            std::error_code size_ec;
            std::error_code time_ec;
            const auto      now_size = std::filesystem::file_size(before.path, size_ec);
            const auto      now_time = std::filesystem::last_write_time(before.path, time_ec);
            if (size_ec || time_ec || now_size == 0) {
                return false;
            }
            if (!before.existed) {
                return true;
            }

            return now_size != before.size || now_time != before.write_time;
        };
        for (int attempt = 0; attempt != 40; ++attempt) {
            std::error_code exists_ec;
            const bool      exists = std::filesystem::exists(temp_pcm_path, exists_ec);
            if (!exists_ec && exists) {
                std::error_code size_ec;
                const auto      size = std::filesystem::file_size(temp_pcm_path, size_ec);
                if (!size_ec && size > 0) {
                    return temp_pcm_path;
                }
            }
            for (const auto &candidate : alternate_pcm_candidates) {
                if (candidate.path == temp_pcm_path || candidate.path == pcm_path) {
                    continue;
                }
                if (candidate_is_fresh(candidate)) {
                    return candidate.path;
                }
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
        }
        return std::nullopt;
    };
    if (rc == 0) {
        if (const auto produced_path = wait_for_pcm_output(); produced_path.has_value()) {
            if (publish_pcm_output(*produced_path)) {
                cache.store(pcm_path);
                if (snapshot_id)
                    *snapshot_id = cache.identity();
                return true;
            }
            gentest::codegen::log_err("gentest_codegen: precompiled module '{}' from '{}' into '{}', "
                                      "but failed to publish it to '{}'\n",
                                      module_name, source_file, produced_path->string(), pcm_path.string());
            return false;
        }
        gentest::codegen::log_err("gentest_codegen: compiler reported success while precompiling named module '{}' from '{}', "
                                  "but no PCM output was produced at '{}' or fallback outputs in '{}'\n",
                                  module_name, source_file, temp_pcm_path.string(), launch_cwd.string());
        return false;
    }

    if (!err_msg.empty()) {
        gentest::codegen::log_err("gentest_codegen: failed to precompile named module '{}' from '{}': {}\n", module_name, source_file,
                                  err_msg);
    } else {
        gentest::codegen::log_err("gentest_codegen: failed to precompile named module '{}' from '{}' (exit code {})\n", module_name,
                                  source_file, rc);
    }
    return false;
}

bool is_clang_like_compiler(std::string_view path) {
    const std::string name = basename_without_extension(path);
    return name == "clang" || name == "clang++" || name == "clang-cl" || has_numeric_suffix_after(name, "clang-") ||
           has_numeric_suffix_after(name, "clang++-");
}

std::optional<std::size_t> parse_jobs_string(std::string_view raw_value) {
    llvm::StringRef value{raw_value.data(), raw_value.size()};
    value = value.trim();
    if (value.empty()) {
        return std::nullopt;
    }
    if (value.equals_insensitive("auto")) {
        return 0;
    }

    std::size_t out    = 0;
    const auto  result = std::from_chars(value.begin(), value.end(), out);
    if (result.ec != std::errc{} || result.ptr != value.end()) {
        return std::nullopt;
    }
    return out;
}

std::string resolve_default_compiler_path(std::string_view explicit_host_clang_path = {}) {
    if (!explicit_host_clang_path.empty()) {
        return resolve_program_invocation_path(explicit_host_clang_path);
    }

    static constexpr std::string_view                kDefault = "clang++";
    static constexpr std::array<std::string_view, 2> kEnvVars = {"CXX", "CC"};

    for (const auto env_name : kEnvVars) {
        const auto env_value = get_env_value(env_name);
        if (!env_value.has_value()) {
            continue;
        }
        auto              resolved  = llvm::sys::findProgramByName(*env_value);
        const std::string candidate = resolved ? *resolved : *env_value;
        if (is_clang_like_compiler(candidate)) {
            return candidate;
        }
    }
#if defined(_WIN32)
    const std::array<std::string, 8> kCandidates = {
        "clang++.exe",
        "clang++",
        "clang.exe",
        "clang",
        fmt::format("clang++-{}.exe", CLANG_VERSION_MAJOR),
        fmt::format("clang++-{}", CLANG_VERSION_MAJOR),
        fmt::format("clang-{}.exe", CLANG_VERSION_MAJOR),
        fmt::format("clang-{}", CLANG_VERSION_MAJOR),
    };
#else
    const std::string                versioned   = std::string("clang++-") + std::to_string(CLANG_VERSION_MAJOR);
    const std::string                versioned_c = std::string("clang-") + std::to_string(CLANG_VERSION_MAJOR);
    const std::array<std::string, 4> kCandidates = {versioned, std::string(kDefault), versioned_c, std::string("clang")};
#endif
    for (const auto &candidate : kCandidates) {
        auto path = llvm::sys::findProgramByName(candidate);
        if (path) {
            return *path;
        }
    }
    return std::string{kDefault};
}

std::optional<std::string> resolve_explicit_host_clang_path(std::string_view raw_value, std::string_view setting_name) {
    if (raw_value.empty()) {
        return std::nullopt;
    }

    std::string resolved = resolve_program_invocation_path(raw_value);
    if (!is_clang_like_compiler(resolved)) {
        gentest::codegen::log_err("gentest_codegen: warning: ignoring {}='{}' because it is not clang-like\n", setting_name, raw_value);
        return std::nullopt;
    }
    return resolved;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool has_option_arg(std::span<const std::string> args, std::string_view option, std::string_view joined_prefix = {}) {
    bool next_is_value = false;
    for (const auto &arg : args) {
        if (next_is_value) {
            return true;
        }
        if (arg == option) {
            next_is_value = true;
            continue;
        }
        if (!joined_prefix.empty() && llvm::StringRef{arg}.starts_with(joined_prefix)) {
            return true;
        }
    }
    return false;
}

bool has_resource_dir_arg(std::span<const std::string> args) { return has_option_arg(args, "-resource-dir", "-resource-dir="); }

bool has_sysroot_arg(std::span<const std::string> args) {
    return has_option_arg(args, "-isysroot", "-isysroot") || has_option_arg(args, "--sysroot", "--sysroot=");
}

bool is_known_compiler_launcher(std::string_view path) {
    const std::string name = basename_without_extension(path);
    return name == "ccache" || name == "sccache" || name == "distcc" || name == "icecc" || name == "buildcache";
}

bool is_known_compiler_driver(std::string_view path) {
    if (is_clang_like_compiler(path)) {
        return true;
    }
    const std::string name = basename_without_extension(path);
    return name == "c++" || name == "g++" || name == "gcc" || name == "cc" || name == "cxx" || name == "cl" || name == "clang-cl";
}

bool is_cmake_env_wrapper_at(const clang::tooling::CommandLineArguments &command_line, std::size_t index) {
    if (index + 2 >= command_line.size()) {
        return false;
    }
    return basename_without_extension(command_line[index]) == "cmake" && command_line[index + 1] == "-E" &&
           command_line[index + 2] == "env";
}

bool is_plain_env_wrapper_at(const clang::tooling::CommandLineArguments &command_line, std::size_t index) {
    if (index >= command_line.size()) {
        return false;
    }
    return basename_without_extension(command_line[index]) == "env";
}

bool is_cmake_env_assignment(std::string_view arg) {
    if (arg.empty() || arg.starts_with('-')) {
        return false;
    }
    const auto eq = arg.find('=');
    return eq != std::string_view::npos && eq != 0;
}

std::size_t advance_past_env_arguments(const clang::tooling::CommandLineArguments &command_line, std::size_t index) {
    while (index < command_line.size()) {
        const std::string_view env_arg = command_line[index];
        if (env_arg == "--") {
            ++index;
            break;
        }
        if (env_arg == "-u" || env_arg == "--unset") {
            index += 2;
            continue;
        }
        if (env_arg.starts_with("-u") || env_arg.starts_with("--unset=") || env_arg.starts_with("--modify-env=") || env_arg == "-i" ||
            env_arg == "--ignore-environment" || is_cmake_env_assignment(env_arg)) {
            ++index;
            continue;
        }
        break;
    }
    return index;
}

std::optional<std::size_t> compiler_arg_index_for_resource_dir_probe(const clang::tooling::CommandLineArguments &command_line) {
    if (command_line.empty()) {
        return std::nullopt;
    }

    std::size_t index = 0;
    while (index < command_line.size()) {
        const std::string_view arg = command_line[index];
        if (arg.empty() || arg == "--") {
            ++index;
            continue;
        }
        if (is_cmake_env_wrapper_at(command_line, index)) {
            index += 3;
            index = advance_past_env_arguments(command_line, index);
            continue;
        }
        if (is_plain_env_wrapper_at(command_line, index)) {
            ++index;
            index = advance_past_env_arguments(command_line, index);
            continue;
        }
        if (is_known_compiler_launcher(arg)) {
            ++index;
            continue;
        }
        if (is_known_compiler_driver(arg) || clang::driver::ToolChain::getTargetAndModeFromProgramName(arg).TargetIsValid) {
            return index;
        }
        return std::nullopt;
    }
    return std::nullopt;
}

std::string compiler_for_resource_dir_probe(const clang::tooling::CommandLineArguments &command_line,
                                            const std::string                          &default_compiler_path) {
    const auto compiler_index = compiler_arg_index_for_resource_dir_probe(command_line);
    if (!compiler_index) {
        return default_compiler_path;
    }
    if (!is_clang_like_compiler(command_line[*compiler_index])) {
        return default_compiler_path;
    }
    return command_line[*compiler_index];
}

std::string resolve_resource_dir(const std::string &compiler_path) {
    if (const auto override_resource_dir = get_env_value("GENTEST_CODEGEN_RESOURCE_DIR");
        override_resource_dir && !override_resource_dir->empty()) {
        if (std::filesystem::exists(*override_resource_dir)) {
            return *override_resource_dir;
        }
        gentest::codegen::log_err("gentest_codegen: warning: GENTEST_CODEGEN_RESOURCE_DIR='{}' does not exist\n", *override_resource_dir);
    }

    if (compiler_path.empty()) {
        return {};
    }

    const std::string resolved_path = resolve_program_invocation_path(compiler_path);

    llvm::SmallString<128> tmp_path;
    int                    tmp_fd = -1;
    if (const auto ec = llvm::sys::fs::createTemporaryFile("gentest_codegen_resource_dir", "txt", tmp_fd, tmp_path)) {
        gentest::codegen::log_err("gentest_codegen: warning: failed to create temp file for resource-dir probe: {}\n", ec.message());
        return {};
    }
    ignore_cleanup_result(llvm::sys::Process::SafelyCloseFileDescriptor(tmp_fd));

    std::string     tmp_path_str = tmp_path.str().str();
    llvm::StringRef tmp_path_ref{tmp_path_str};

    std::array<llvm::StringRef, 2>                clang_args = {llvm::StringRef(resolved_path), llvm::StringRef("-print-resource-dir")};
    std::array<std::optional<llvm::StringRef>, 3> redirects  = {std::nullopt, tmp_path_ref, std::nullopt};

    std::string err_msg;
    const int   rc = llvm::sys::ExecuteAndWait(resolved_path, clang_args, std::nullopt, redirects, 0, 0, &err_msg);
    if (rc != 0) {
        if (!err_msg.empty()) {
            gentest::codegen::log_err("gentest_codegen: warning: failed to query clang resource dir: {}\n", err_msg);
        }
        ignore_cleanup_result(llvm::sys::fs::remove(tmp_path_str));
        return {};
    }

    std::error_code io_ec;
    auto            in = llvm::MemoryBuffer::getFile(tmp_path_str);
    ignore_cleanup_result(llvm::sys::fs::remove(tmp_path_str));
    if (!in) {
        io_ec = in.getError();
        gentest::codegen::log_err("gentest_codegen: warning: failed to read clang resource dir output: {}\n", io_ec.message());
        return {};
    }

    std::string resource_dir = (*in)->getBuffer().str();
    auto        trimmed      = llvm::StringRef(resource_dir).trim();
    return trimmed.str();
}

// NOLINTNEXTLINE(modernize-use-string-view): the macOS branch returns an owned SDK path.
std::string resolve_default_sysroot() {
#if !defined(__APPLE__)
    return {};
#else
    if (const auto sdkroot = get_env_value("SDKROOT"); sdkroot && !sdkroot->empty()) {
        return *sdkroot;
    }

    auto xcrun_path = llvm::sys::findProgramByName("xcrun");
    if (!xcrun_path) {
        return {};
    }

    llvm::SmallString<128> tmp_path;
    int                    tmp_fd = -1;
    if (const auto ec = llvm::sys::fs::createTemporaryFile("gentest_codegen_sysroot", "txt", tmp_fd, tmp_path)) {
        gentest::codegen::log_err("gentest_codegen: warning: failed to create temp file for sysroot probe: {}\n", ec.message());
        return {};
    }
    (void)llvm::sys::Process::SafelyCloseFileDescriptor(tmp_fd);

    std::string     tmp_path_str = tmp_path.str().str();
    llvm::StringRef tmp_path_ref{tmp_path_str};

    std::array<llvm::StringRef, 4> xcrun_args = {
        llvm::StringRef(*xcrun_path),
        llvm::StringRef("--sdk"),
        llvm::StringRef("macosx"),
        llvm::StringRef("--show-sdk-path"),
    };
    std::array<std::optional<llvm::StringRef>, 3> redirects = {std::nullopt, tmp_path_ref, std::nullopt};

    std::string err_msg;
    const int   rc = llvm::sys::ExecuteAndWait(*xcrun_path, xcrun_args, std::nullopt, redirects, 0, 0, &err_msg);
    if (rc != 0) {
        if (!err_msg.empty()) {
            gentest::codegen::log_err("gentest_codegen: warning: failed to query macOS SDK path: {}\n", err_msg);
        }
        (void)llvm::sys::fs::remove(tmp_path_str);
        return {};
    }

    auto in = llvm::MemoryBuffer::getFile(tmp_path_str);
    (void)llvm::sys::fs::remove(tmp_path_str);
    if (!in) {
        gentest::codegen::log_err("gentest_codegen: warning: failed to read macOS SDK path probe output: {}\n", in.getError().message());
        return {};
    }

    return llvm::StringRef((*in)->getBuffer()).trim().str();
#endif
}

enum class MockPhaseCommand {
    None,
    InspectMocks,
    EmitMocks,
};

struct ParsedArguments {
    CollectorOptions                   options;
    std::optional<std::string>         explicit_host_clang_path;
    MockPhaseCommand                   mock_phase                           = MockPhaseCommand::None;
    bool                               inspect_source                       = false;
    bool                               removed_output_requested             = false;
    bool                               removed_template_requested           = false;
    bool                               removed_no_include_sources_requested = false;
    bool                               invalid_arguments                    = false;
    std::vector<std::filesystem::path> inspect_include_dirs;
};

ParsedArguments parse_arguments(int argc, const char **argv) {
    static llvm::cl::OptionCategory   category{"gentest codegen"};
    static llvm::cl::opt<unsigned>    benchmark_api_version_option{"require-benchmark-api-version",
                                                                   llvm::cl::desc("Require the generator's benchmark metadata API version"),
                                                                   llvm::cl::init(1), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> output_option{"output", llvm::cl::desc("Removed legacy manifest/single-TU output source file option"),
                                                    llvm::cl::init(""), llvm::cl::cat(category), llvm::cl::Hidden};
    static llvm::cl::opt<std::string> tu_out_dir_option{"output-dir", llvm::cl::desc("Directory for generated files"), llvm::cl::init(""),
                                                        llvm::cl::cat(category)};
    static llvm::cl::alias            legacy_output_dir{"tu-out-dir", llvm::cl::aliasopt(tu_out_dir_option), llvm::cl::Hidden,
                                                        llvm::cl::cat(category)};
    static llvm::cl::list<std::string> tu_header_output_option{"tu-header-output",
                                                               llvm::cl::desc("Generated header path (repeat once per input, in order)"),
                                                               llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> header_registration_output_option{
        "header-registration-output", llvm::cl::desc("Header registration source path (repeat once per input, in order)"),
        llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    // Older build helpers pass one occurrence per input, in source order.
    static llvm::cl::alias legacy_registration_output{"textual-registration-output", llvm::cl::aliasopt(header_registration_output_option),
                                                      llvm::cl::ZeroOrMore, llvm::cl::Hidden, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> module_wrapper_output_option{"module-wrapper-output",
                                                                    llvm::cl::desc("Module wrapper path (repeat once per input, in order)"),
                                                                    llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> module_registration_output_option{
        "module-registration-output", llvm::cl::desc("Module registration source path (repeat once per input, in order)"),
        llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::opt<bool> prune_registrations{"prune-registrations",
                                                   llvm::cl::desc("Remove obsolete registrations in a dedicated target output directory"),
                                                   llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  artifact_manifest_option{"artifact-manifest",
                                                                llvm::cl::desc("Path to a generated artifact manifest JSON file"),
                                                                llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::list<std::string> compile_context_id_option{
        "compile-context-id", llvm::cl::desc("Identifier for the compiler settings (repeat once per input, in order)"),
        llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> scan_slot_kind_option{
        "input-kind", llvm::cl::desc("Header registration input: source or header (repeat once per input, in order)"), llvm::cl::ZeroOrMore,
        llvm::cl::cat(category)};
    static llvm::cl::alias            legacy_input_kind{"scan-slot-kind", llvm::cl::aliasopt(scan_slot_kind_option), llvm::cl::ZeroOrMore,
                                                        llvm::cl::Hidden, llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> compdb_option{"compdb", llvm::cl::desc("Directory containing compile_commands.json"),
                                                    llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> source_root_option{
        "source-root", llvm::cl::desc("Source root used to emit stable relative paths in gentest::Case.file"), llvm::cl::init(""),
        llvm::cl::cat(category)};
    static llvm::cl::opt<bool> no_include_sources_option{"no-include-sources",
                                                         llvm::cl::desc("Removed legacy manifest-mode source-include escape hatch"),
                                                         llvm::cl::init(false), llvm::cl::cat(category), llvm::cl::Hidden};
    static llvm::cl::opt<bool> strict_fixture_option{
        "strict-fixture", llvm::cl::desc("Treat member tests on suite/global fixtures as errors (deprecated env: GENTEST_STRICT_FIXTURE)"),
        llvm::cl::init(false), llvm::cl::cat(category)};
    static llvm::cl::opt<bool>        quiet_clang_option{"quiet-clang", llvm::cl::desc("Suppress clang diagnostics"), llvm::cl::init(false),
                                                         llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> scan_deps_executable_option{
        "clang-scan-deps", llvm::cl::desc("Path to the clang-scan-deps executable used for named-module dependency discovery"),
        llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> host_clang_option{
        "host-clang", llvm::cl::desc("Path to the host Clang executable used for Clang-only codegen operations"), llvm::cl::init(""),
        llvm::cl::cat(category)};
    static llvm::cl::opt<bool> shared_registration_option{
        "shared-registration", llvm::cl::desc("Import gentest_registration in generated module registration sources"),
        llvm::cl::init(false), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> cmake_module_map_option{
        "cmake-module-map", llvm::cl::desc("Clang version and module map of the CMake gentest importer (version:path)"), llvm::cl::init(""),
        llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> module_provider_compdb_option{
        "module-provider-compdb", llvm::cl::desc("Directory of compile commands for linked module providers in the active configuration"),
        llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::list<std::string> external_module_file_option{
        "external-module-file", llvm::cl::desc("Module interface to resolve with the importing file's compiler settings"),
        llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> external_module_source_option{"external-module-source",
                                                                     llvm::cl::desc("Explicit named-module source mapping (module=path)"),
                                                                     llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::opt<unsigned>     jobs_option{"jobs", llvm::cl::desc("Maximum number of files to process in parallel (0=auto)"),
                                                   llvm::cl::init(0), llvm::cl::cat(category)};
    static llvm::cl::opt<bool>         discover_mocks_option{
        "discover-mocks", llvm::cl::desc("Enable explicit gentest::mock<T> discovery and generated mock outputs"), llvm::cl::init(false),
        llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  mock_backend_option{"mock-backend",
                                                           llvm::cl::desc("Mock output backend: gentest, gmock, or trompeloeil"),
                                                           llvm::cl::init("gentest"), llvm::cl::cat(category)};
    static llvm::cl::list<std::string> source_option{llvm::cl::Positional, llvm::cl::desc("Input source files"), llvm::cl::ZeroOrMore,
                                                     llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  template_option{"template",
                                                       llvm::cl::desc("Removed legacy manifest/single-TU template source option"),
                                                       llvm::cl::init(""), llvm::cl::cat(category), llvm::cl::Hidden};
    static llvm::cl::opt<std::string>  mock_registry_option{"mock-registry", llvm::cl::desc("Path to the generated mock registry header"),
                                                            llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  mock_impl_option{"mock-impl", llvm::cl::desc("Path to the generated mock implementation source"),
                                                        llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  mock_public_header_option{"mock-public-header",
                                                                 llvm::cl::desc("Path to a generated public header for mock definitions"),
                                                                 llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  mock_aggregate_module_output_option{"mock-aggregate-module-output",
                                                                           llvm::cl::desc("Generated module that re-exports mocks"),
                                                                           llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string>  mock_aggregate_module_name_option{
        "mock-aggregate-module-name", llvm::cl::desc("Named module declared by --mock-aggregate-module-output"), llvm::cl::init(""),
        llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> mock_manifest_output_option{"mock-manifest-output",
                                                                  llvm::cl::desc("Path to a generated mock discovery manifest JSON file"),
                                                                  llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> mock_manifest_input_option{"mock-manifest-input",
                                                                 llvm::cl::desc("Read mock discovery data from a mock manifest JSON file"),
                                                                 llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> mock_registration_manifest_option{
        "mock-registration-manifest", llvm::cl::desc("Read mock discovery data to reject unsupported direct module-owned mock attachment"),
        llvm::cl::init(""), llvm::cl::cat(category)};
    static llvm::cl::list<std::string> mock_domain_registry_output_option{
        "mock-domain-registry-output", llvm::cl::desc("Mock registry header path (first outside modules, then one per named module)"),
        llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> mock_include_root_option{
        "mock-include-root",
        llvm::cl::desc("Public include root used to spell mocked type definition headers (repeatable; closest root wins)"),
        llvm::cl::ZeroOrMore, llvm::cl::cat(category)};
    static llvm::cl::list<std::string> mock_domain_impl_output_option{
        "mock-domain-impl-output", llvm::cl::desc("Mock implementation header path (same order as registry headers)"), llvm::cl::ZeroOrMore,
        llvm::cl::cat(category)};
    static llvm::cl::opt<std::string> depfile_option{"depfile", llvm::cl::desc("Path to the generated depfile"), llvm::cl::init(""),
                                                     llvm::cl::cat(category)};
    static llvm::cl::opt<bool>        reuse_modules_option{"reuse-modules", llvm::cl::desc("Reuse the precompiled gentest module on Linux"),
                                                           llvm::cl::init(false), llvm::cl::cat(category)};
    static llvm::cl::opt<bool>        incremental_option{"incremental", llvm::cl::desc("Reuse unchanged header registration results"),
                                                         llvm::cl::init(false), llvm::cl::cat(category)};
    static llvm::cl::opt<bool> check_option{"check", llvm::cl::desc("Validate attributes only; do not emit code"), llvm::cl::init(false),
                                            llvm::cl::cat(category)};
    static llvm::cl::opt<bool> inspect_source_option{"inspect-source", llvm::cl::desc("Inspect one source and print source-shape facts"),
                                                     llvm::cl::init(false), llvm::cl::cat(category)};
    static llvm::cl::list<std::string> inspect_include_dir_option{"inspect-include-dir",
                                                                  llvm::cl::desc("Additional include search path for --inspect-source"),
                                                                  llvm::cl::ZeroOrMore, llvm::cl::cat(category)};

    // Split tool args from trailing clang args after `--` ourselves because
    // llvm::cl positional parsing is otherwise prone to consuming everything.
    std::vector<const char *> tool_argv;
    tool_argv.reserve(static_cast<std::size_t>(argc));
    tool_argv.push_back(argv[0]);

    std::vector<std::string> clang_args;
    bool                     clang_mode = false;
    MockPhaseCommand         mock_phase = MockPhaseCommand::None;
    for (int i = 1; i < argc; ++i) {
        const std::string_view arg = argv[i] ? std::string_view(argv[i]) : std::string_view{};
        if (!clang_mode && arg == "--") {
            clang_mode = true;
            continue;
        }
        if (clang_mode) {
            clang_args.emplace_back(arg);
        } else if (i == 1 && arg == "inspect-mocks") {
            mock_phase = MockPhaseCommand::InspectMocks;
        } else if (i == 1 && arg == "emit-mocks") {
            mock_phase = MockPhaseCommand::EmitMocks;
        } else {
            tool_argv.push_back(argv[i]);
        }
    }

    llvm::cl::HideUnrelatedOptions(category);
    llvm::cl::ParseCommandLineOptions(static_cast<int>(tool_argv.size()), tool_argv.data(), "gentest clang code generator\n");

    CollectorOptions opts;
    if (!tu_out_dir_option.getValue().empty()) {
        opts.tu_output_dir = std::filesystem::path{tu_out_dir_option.getValue()};
    }
    opts.sources.assign(source_option.begin(), source_option.end());
    opts.tu_output_headers.assign(tu_header_output_option.begin(), tu_header_output_option.end());
    opts.header_registration_outputs.assign(header_registration_output_option.begin(), header_registration_output_option.end());
    opts.module_wrapper_outputs.assign(module_wrapper_output_option.begin(), module_wrapper_output_option.end());
    opts.module_registration_outputs.assign(module_registration_output_option.begin(), module_registration_output_option.end());
    opts.scan_slot_kinds.assign(scan_slot_kind_option.begin(), scan_slot_kind_option.end());
    // Keep manifest and discovery cache values stable for existing build integrations.
    for (auto &kind : opts.scan_slot_kinds) {
        if (kind == "source")
            kind = "authored-tu";
        else if (kind == "header")
            kind = "fallback-header";
    }

    opts.compile_context_ids.assign(compile_context_id_option.begin(), compile_context_id_option.end());
    opts.header_declaration_registration = !opts.header_registration_outputs.empty();
    opts.module_importer_registration    = !opts.module_registration_outputs.empty();
    if (!artifact_manifest_option.getValue().empty()) {
        opts.prune_registrations    = prune_registrations.getValue();
        opts.artifact_manifest_path = std::filesystem::path{artifact_manifest_option.getValue()};
    }
    opts.clang_args = std::move(clang_args);
    strip_shell_control_tail(opts.clang_args);
    opts.reuse_modules = reuse_modules_option.getValue();
    opts.incremental   = incremental_option.getValue();
    opts.check_only    = check_option.getValue();
    opts.quiet_clang   = quiet_clang_option.getValue();
    if (scan_deps_executable_option.getNumOccurrences() != 0 && !scan_deps_executable_option.getValue().empty()) {
        opts.clang_scan_deps_executable = std::filesystem::path{scan_deps_executable_option.getValue()};
    } else if (const auto scan_deps_env = get_env_value("GENTEST_CODEGEN_CLANG_SCAN_DEPS"); scan_deps_env && !scan_deps_env->empty()) {
        opts.clang_scan_deps_executable = std::filesystem::path{*scan_deps_env};
    }
    opts.shared_registration = shared_registration_option.getValue();
    opts.cmake_module_map    = cmake_module_map_option.getValue();
    if (!module_provider_compdb_option.getValue().empty()) {
        opts.module_provider_compdb = std::filesystem::path{module_provider_compdb_option.getValue()};
    }

    // File sets supply paths without module names. Probe these alongside explicit mappings
    // so conditional declarations use the importing translation unit's compiler flags.
    for (const auto &source_file : external_module_file_option) {
        opts.explicit_module_sources_by_name[""].emplace_back(source_file);
    }

    for (const auto &raw_mapping : external_module_source_option) {
        const auto separator = raw_mapping.find('=');
        if (separator == std::string::npos || separator == 0 || separator + 1 >= raw_mapping.size()) {
            gentest::codegen::log_err("gentest_codegen: warning: ignoring invalid --external-module-source='{}'\n", raw_mapping);
            continue;
        }
        const std::string     module_name = raw_mapping.substr(0, separator);
        std::filesystem::path source_path{raw_mapping.substr(separator + 1)};
        opts.explicit_module_sources_by_name[module_name].push_back(std::move(source_path));
    }
    opts.strict_fixture = [&] {
        if (strict_fixture_option.getValue()) {
            return true;
        }
        const auto strict_env = get_env_value("GENTEST_STRICT_FIXTURE");
        return strict_env && *strict_env != "0";
    }();
    opts.jobs              = static_cast<std::size_t>(jobs_option.getValue());
    opts.discover_mocks    = discover_mocks_option.getValue() || mock_phase == MockPhaseCommand::InspectMocks;
    bool invalid_arguments = false;
    if (benchmark_api_version_option.getValue() != 1) {
        gentest::codegen::log_err("gentest_codegen: unsupported required benchmark API version {}; this generator supports version 1\n",
                                  benchmark_api_version_option.getValue());
        invalid_arguments = true;
    }
    if (const auto parsed_backend = parse_mock_backend(mock_backend_option.getValue()); parsed_backend.has_value()) {
        opts.mock_backend = *parsed_backend;
    } else {
        gentest::codegen::log_err("gentest_codegen: invalid --mock-backend='{}'; expected gentest, gmock, or trompeloeil\n",
                                  mock_backend_option.getValue());
        invalid_arguments = true;
    }
    if (jobs_option.getNumOccurrences() == 0) {
        const auto jobs_env = get_env_value("GENTEST_CODEGEN_JOBS");
        if (jobs_env) {
            const auto parsed = parse_jobs_string(*jobs_env);
            if (!parsed) {
                gentest::codegen::log_err("gentest_codegen: warning: ignoring invalid GENTEST_CODEGEN_JOBS='{}'\n", *jobs_env);
            } else {
                opts.jobs = *parsed;
            }
        }
    }
    std::optional<std::string> explicit_host_clang_path;
    if (host_clang_option.getNumOccurrences() != 0 && !host_clang_option.getValue().empty()) {
        explicit_host_clang_path = resolve_explicit_host_clang_path(host_clang_option.getValue(), "--host-clang");
    } else if (const auto host_clang_env = get_env_value("GENTEST_CODEGEN_HOST_CLANG"); host_clang_env && !host_clang_env->empty()) {
        explicit_host_clang_path = resolve_explicit_host_clang_path(*host_clang_env, "GENTEST_CODEGEN_HOST_CLANG");
    }
    if (!mock_registry_option.getValue().empty()) {
        opts.mock_registry_path = std::filesystem::path{mock_registry_option.getValue()};
    }
    if (!mock_impl_option.getValue().empty()) {
        opts.mock_impl_path = std::filesystem::path{mock_impl_option.getValue()};
    }
    if (!mock_public_header_option.getValue().empty()) {
        opts.mock_public_header_path = std::filesystem::path{mock_public_header_option.getValue()};
    }
    if (!mock_aggregate_module_output_option.getValue().empty()) {
        opts.mock_aggregate_module_path = std::filesystem::path{mock_aggregate_module_output_option.getValue()};
    }
    if (!mock_aggregate_module_name_option.getValue().empty()) {
        opts.mock_aggregate_module_name = mock_aggregate_module_name_option.getValue();
    }
    if (!mock_manifest_output_option.getValue().empty()) {
        opts.mock_manifest_output_path = std::filesystem::path{mock_manifest_output_option.getValue()};
    }
    if (!mock_manifest_input_option.getValue().empty()) {
        opts.mock_manifest_input_path = std::filesystem::path{mock_manifest_input_option.getValue()};
    }
    if (!mock_registration_manifest_option.getValue().empty()) {
        opts.mock_registration_manifest_path = std::filesystem::path{mock_registration_manifest_option.getValue()};
    }
    opts.mock_domain_registry_outputs.assign(mock_domain_registry_output_option.begin(), mock_domain_registry_output_option.end());
    opts.mock_domain_impl_outputs.assign(mock_domain_impl_output_option.begin(), mock_domain_impl_output_option.end());
    for (const auto &root : mock_include_root_option) {
        if (!root.empty()) {
            opts.mock_include_roots.emplace_back(root);
        }
    }
    if (!depfile_option.getValue().empty()) {
        opts.depfile_path = std::filesystem::path{depfile_option.getValue()};
    }
    if (!compdb_option.getValue().empty()) {
        opts.compilation_database = std::filesystem::path{compdb_option.getValue()};
    }
    if (!source_root_option.getValue().empty()) {
        opts.source_root = std::filesystem::path{source_root_option.getValue()};
    }
    if (!opts.explicit_module_sources_by_name.empty()) {
        const std::filesystem::path explicit_module_base =
            opts.source_root.has_value() ? *opts.source_root : std::filesystem::current_path();
        for (auto &[_, source_paths] : opts.explicit_module_sources_by_name) {
            for (auto &source_path : source_paths) {
                if (source_path.is_relative()) {
                    source_path = explicit_module_base / source_path;
                }
            }
        }
    }
    if (!inspect_source_option.getValue() && mock_phase == MockPhaseCommand::None && !opts.check_only && opts.tu_output_dir.empty() &&
        opts.mock_manifest_output_path.empty() && opts.mock_manifest_input_path.empty() && output_option.getNumOccurrences() == 0 &&
        template_option.getNumOccurrences() == 0) {
        gentest::codegen::log_err_raw("gentest_codegen: --output-dir is required unless --check is specified\n");
    }
    const auto no_include_sources_env = get_env_value("GENTEST_NO_INCLUDE_SOURCES");
    return ParsedArguments{
        .options                    = std::move(opts),
        .explicit_host_clang_path   = std::move(explicit_host_clang_path),
        .mock_phase                 = mock_phase,
        .inspect_source             = inspect_source_option.getValue(),
        .removed_output_requested   = output_option.getNumOccurrences() != 0,
        .removed_template_requested = template_option.getNumOccurrences() != 0,
        .removed_no_include_sources_requested =
            no_include_sources_option.getValue() || (no_include_sources_env && *no_include_sources_env != "0"),
        .invalid_arguments = invalid_arguments,
        .inspect_include_dirs =
            [&]() {
                std::vector<std::filesystem::path> paths;
                paths.reserve(inspect_include_dir_option.size());
                for (const auto &path : inspect_include_dir_option) {
                    paths.emplace_back(path);
                }
                return paths;
            }(),
    };
}

void diagnose_missing_mock_phase_manifest(MockPhaseCommand mock_phase, const CollectorOptions &options) {
    if (mock_phase == MockPhaseCommand::InspectMocks && options.mock_manifest_output_path.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: inspect-mocks requires --mock-manifest-output\n");
    }
    if (mock_phase == MockPhaseCommand::EmitMocks && options.mock_manifest_input_path.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: emit-mocks requires --mock-manifest-input\n");
    }
}

[[nodiscard]] bool validate_mock_phase_command(MockPhaseCommand mock_phase, const CollectorOptions &options) {
    if (mock_phase == MockPhaseCommand::InspectMocks) {
        if (options.mock_manifest_output_path.empty()) {
            return false;
        }
        if (!options.mock_registration_manifest_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: inspect-mocks cannot be combined with --mock-registration-manifest\n");
            return false;
        }
        if (!options.mock_manifest_input_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: inspect-mocks cannot be combined with --mock-manifest-input\n");
            return false;
        }
        if (options.check_only) {
            gentest::codegen::log_err_raw("gentest_codegen: inspect-mocks cannot be combined with --check\n");
            return false;
        }
        if (!options.tu_output_dir.empty() || !options.artifact_manifest_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: inspect-mocks only writes a mock manifest\n");
            return false;
        }
        if (!options.mock_registry_path.empty() || !options.mock_impl_path.empty() || !options.mock_public_header_path.empty() ||
            !options.mock_aggregate_module_path.empty() || !options.mock_domain_registry_outputs.empty() ||
            !options.mock_domain_impl_outputs.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: inspect-mocks cannot be combined with final mock output paths\n");
            return false;
        }
    }
    if (mock_phase == MockPhaseCommand::EmitMocks) {
        if (options.mock_manifest_input_path.empty()) {
            return false;
        }
        if (!options.mock_registration_manifest_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: emit-mocks cannot be combined with --mock-registration-manifest\n");
            return false;
        }
        if (!options.mock_manifest_output_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: emit-mocks cannot be combined with --mock-manifest-output\n");
            return false;
        }
    }
    return true;
}

} // namespace

int run_codegen_tool(int argc, const char **argv) {
    llvm::InitLLVM llvm_init(argc, argv);

    // Clang validates executable target prefixes against LLVM's registry when it loads compile commands.
    llvm::InitializeAllTargetInfos();

    // Dispatch the validator after expanding a response file, just as the
    // ordinary LLVM option parser does for code generation.
    if (argc == 2 && argv[1] && argv[1][0] == '@') {
        auto expanded = read_response_file_arguments(std::filesystem::path{argv[1] + 1});
        if (!expanded.empty() && expanded.front() == "validate-artifact-manifest") {
            std::vector<const char *> pointers;
            pointers.reserve(expanded.size());
            for (const auto &arg : expanded)
                pointers.push_back(arg.c_str());
            return run_artifact_manifest_validator(static_cast<int>(pointers.size()), pointers.data());
        }
    }

    if (argc >= 2 && argv[1] != nullptr && std::string_view{argv[1]} == "validate-artifact-manifest") {
        return run_artifact_manifest_validator(argc - 1, argv + 1);
    }

    const auto  parsed_arguments = parse_arguments(argc, argv);
    const auto &options          = parsed_arguments.options;
    if (parsed_arguments.invalid_arguments) {
        return 1;
    }
    if (parsed_arguments.removed_output_requested) {
        gentest::codegen::log_err_raw(
            "gentest_codegen: --output legacy manifest/single-TU mode was removed in gentest 2.0.0; use --output-dir with explicit "
            "per-input outputs instead\n");
        return 1;
    }
    if (parsed_arguments.removed_template_requested) {
        gentest::codegen::log_err_raw(
            "gentest_codegen: --template was removed with legacy manifest/single-TU mode in gentest 2.0.0; use explicit per-input "
            "registration outputs instead\n");
        return 1;
    }
    if (parsed_arguments.removed_no_include_sources_requested) {
        gentest::codegen::log_err_raw(
            "gentest_codegen: --no-include-sources/GENTEST_NO_INCLUDE_SOURCES was removed with legacy manifest mode in gentest 2.0.0; "
            "gentest compiles your source files separately from the generated registration files\n");
        return 1;
    }
    diagnose_missing_mock_phase_manifest(parsed_arguments.mock_phase, options);
    if (parsed_arguments.inspect_source) {
        if (options.sources.size() != 1) {
            gentest::codegen::log_err("gentest_codegen: --inspect-source expects exactly 1 input source, got {}\n", options.sources.size());
            return 1;
        }

        const std::filesystem::path source_path{options.sources.front()};
        if (!std::filesystem::exists(source_path)) {
            gentest::codegen::log_err("gentest_codegen: source '{}' does not exist\n", source_path.string());
            return 1;
        }

        const auto inspection = gentest::codegen::inspect_source(source_path, parsed_arguments.inspect_include_dirs, options.clang_args);
        llvm::outs() << "module_name=";
        if (inspection.module_name.has_value()) {
            llvm::outs() << *inspection.module_name;
        }
        llvm::outs() << "\nimports_gentest_mock=" << (inspection.imports_gentest_mock ? "1" : "0") << "\n";
        return 0;
    }

    if (!validate_mock_phase_command(parsed_arguments.mock_phase, options)) {
        return 1;
    }
    if (options.mock_aggregate_module_path.empty() != options.mock_aggregate_module_name.empty()) {
        gentest::codegen::log_err_raw(
            "gentest_codegen: --mock-aggregate-module-output and --mock-aggregate-module-name must be provided together\n");
        return 1;
    }

    const bool mock_manifest_emit_mode = !options.mock_manifest_input_path.empty();
    const bool mock_manifest_discovery_only =
        !options.mock_manifest_output_path.empty() && options.tu_output_dir.empty() && !mock_manifest_emit_mode;

    if (mock_manifest_emit_mode) {
        if (!options.sources.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-input does not accept positional source files\n");
            return 1;
        }
        if (options.discover_mocks) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-input cannot be combined with --discover-mocks\n");
            return 1;
        }
        if (!options.mock_manifest_output_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-input cannot be combined with --mock-manifest-output\n");
            return 1;
        }
        if (!options.tu_output_dir.empty() || !options.artifact_manifest_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-input only emits mock outputs\n");
            return 1;
        }
        if (!options.tu_output_headers.empty() || !options.header_registration_outputs.empty() || !options.module_wrapper_outputs.empty() ||
            !options.module_registration_outputs.empty() || !options.scan_slot_kinds.empty() || !options.compile_context_ids.empty() ||
            !options.mock_registration_manifest_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-input cannot be combined with source/TU planning options\n");
            return 1;
        }
        if (!options.mock_public_header_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-input cannot be combined with --mock-public-header\n");
            return 1;
        }

        auto manifest = gentest::codegen::mock_manifest::read(options.mock_manifest_input_path);
        if (!manifest.error.empty()) {
            gentest::codegen::log_err("gentest_codegen: {}\n", manifest.error);
            return 1;
        }

        auto        emit_options = options;
        std::string manifest_domain_error;
        emit_options.mock_output_domain_modules = manifest.mock_output_domain_modules;
        if (!validate_manifest_mock_domain_modules(manifest.mocks, emit_options.mock_output_domain_modules, manifest_domain_error)) {
            gentest::codegen::log_err("gentest_codegen: {}\n", manifest_domain_error);
            return 1;
        }

        std::string mock_domain_error;
        if (!gentest::codegen::validate_mock_output_domains(emit_options, mock_domain_error)) {
            gentest::codegen::log_err("gentest_codegen: {}\n", mock_domain_error);
            return 1;
        }
        std::string generated_artifact_error;
        if (!gentest::codegen::validate_generated_artifact_outputs(emit_options, generated_artifact_error)) {
            gentest::codegen::log_err("gentest_codegen: {}\n", generated_artifact_error);
            return 1;
        }
        if (options.check_only) {
            return 0;
        }
        if (!emit_options.mock_aggregate_module_path.empty() && !has_named_module_mock(manifest.mocks)) {
            gentest::codegen::log_err("gentest_codegen: mock aggregate module '{}' has no named-module mocks to re-export\n",
                                      emit_options.mock_aggregate_module_name);
            return 1;
        }
        if (!write_mock_aggregate_module(emit_options, emit_options.mock_output_domain_modules)) {
            return 1;
        }
        const std::vector<TestCaseInfo>    empty_cases;
        const std::vector<FixtureDeclInfo> empty_fixtures;
        const int                          emit_status = gentest::codegen::emit(emit_options, empty_cases, empty_fixtures, manifest.mocks);
        if (emit_status != 0) {
            return emit_status;
        }
        std::vector<std::string> depfile_dependencies{options.mock_manifest_input_path.generic_string()};
        if (!write_depfile(emit_options, depfile_dependencies)) {
            return 1;
        }
        return 0;
    }

    if (options.sources.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: at least one input source file is required\n");
        return 1;
    }
    if (!options.mock_manifest_output_path.empty() && !options.discover_mocks) {
        gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-output requires --discover-mocks\n");
        return 1;
    }
    if (!options.mock_registration_manifest_path.empty()) {
        if (options.discover_mocks) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-registration-manifest cannot be combined with --discover-mocks\n");
            return 1;
        }
        if (!options.mock_manifest_output_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-registration-manifest cannot be combined with --mock-manifest-output\n");
            return 1;
        }
        if (!options.mock_manifest_input_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-registration-manifest cannot be combined with --mock-manifest-input\n");
            return 1;
        }
        if (options.tu_output_dir.empty() || options.module_registration_outputs.empty()) {
            gentest::codegen::log_err_raw(
                "gentest_codegen: --mock-registration-manifest requires --output-dir and --module-registration-output\n");
            return 1;
        }
        if (!options.module_wrapper_outputs.empty()) {
            gentest::codegen::log_err_raw(
                "gentest_codegen: --mock-registration-manifest is only supported with module registration outputs\n");
            return 1;
        }
        if (!options.mock_registry_path.empty() || !options.mock_impl_path.empty() || !options.mock_public_header_path.empty() ||
            !options.mock_aggregate_module_path.empty() || !options.mock_domain_registry_outputs.empty() ||
            !options.mock_domain_impl_outputs.empty()) {
            gentest::codegen::log_err_raw(
                "gentest_codegen: --mock-registration-manifest cannot be combined with final mock output paths\n");
            return 1;
        }
    }
    if (mock_manifest_discovery_only && (!options.mock_registry_path.empty() || !options.mock_impl_path.empty() ||
                                         !options.mock_public_header_path.empty() || !options.mock_aggregate_module_path.empty() ||
                                         !options.mock_domain_registry_outputs.empty() || !options.mock_domain_impl_outputs.empty())) {
        gentest::codegen::log_err_raw(
            "gentest_codegen: --mock-manifest-output without --output-dir cannot be combined with final mock output paths\n");
        return 1;
    }
    if (mock_manifest_discovery_only && !options.artifact_manifest_path.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --mock-manifest-output without --output-dir cannot emit artifact manifests\n");
        return 1;
    }

    if (!options.tu_output_headers.empty() && options.tu_output_dir.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --tu-header-output requires --output-dir\n");
        return 1;
    }
    if (!options.tu_output_headers.empty() && options.tu_output_headers.size() != options.sources.size()) {
        gentest::codegen::log_err("gentest_codegen: expected {} --tu-header-output value(s) for {} input source(s), got {}\n",
                                  options.sources.size(), options.sources.size(), options.tu_output_headers.size());
        return 1;
    }
    if (!options.header_registration_outputs.empty() && options.tu_output_dir.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --header-registration-output requires --output-dir\n");
        return 1;
    }
    if (!options.header_registration_outputs.empty() && options.header_registration_outputs.size() != options.sources.size()) {
        gentest::codegen::log_err("gentest_codegen: expected {} --header-registration-output value(s) for {} input source(s), got {}\n",
                                  options.sources.size(), options.sources.size(), options.header_registration_outputs.size());
        return 1;
    }
    if (!options.header_registration_outputs.empty() &&
        (!options.module_wrapper_outputs.empty() || !options.module_registration_outputs.empty() || !options.tu_output_headers.empty())) {
        gentest::codegen::log_err_raw(
            "gentest_codegen: --header-registration-output cannot be combined with wrapper, module, or registration-header outputs\n");
        return 1;
    }
    if (!options.module_wrapper_outputs.empty() && options.tu_output_dir.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --module-wrapper-output requires --output-dir\n");
        return 1;
    }
    if (!options.module_wrapper_outputs.empty() && options.module_wrapper_outputs.size() != options.sources.size()) {
        gentest::codegen::log_err("gentest_codegen: expected {} --module-wrapper-output value(s) for {} input source(s), got {}\n",
                                  options.sources.size(), options.sources.size(), options.module_wrapper_outputs.size());
        return 1;
    }
    if (options.shared_registration && options.module_registration_outputs.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --shared-registration requires --module-registration-output\n");
        return 1;
    }
    if (!options.module_registration_outputs.empty() && options.tu_output_dir.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --module-registration-output requires --output-dir\n");
        return 1;
    }
    if (!options.module_registration_outputs.empty() && options.module_registration_outputs.size() != options.sources.size()) {
        gentest::codegen::log_err("gentest_codegen: expected {} --module-registration-output value(s) for {} input source(s), got {}\n",
                                  options.sources.size(), options.sources.size(), options.module_registration_outputs.size());
        return 1;
    }
    if (!options.module_registration_outputs.empty() && !options.module_wrapper_outputs.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --module-registration-output cannot be combined with --module-wrapper-output\n");
        return 1;
    }
    if (!options.mock_public_header_path.empty()) {
        if (options.mock_registry_path.empty() || options.mock_impl_path.empty()) {
            gentest::codegen::log_err_raw("gentest_codegen: --mock-public-header requires --mock-registry and --mock-impl\n");
            return 1;
        }
        if (options.sources.size() != 1) {
            gentest::codegen::log_err("gentest_codegen: --mock-public-header expects exactly 1 input source, got {}\n",
                                      options.sources.size());
            return 1;
        }
    }
    std::string compile_context_error;
    if (!validate_compile_context_ids(options, compile_context_error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", compile_context_error);
        return 1;
    }
    std::string scan_slot_error;
    if (!validate_scan_slot_kinds(options, scan_slot_error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", scan_slot_error);
        return 1;
    }
    const std::string explicit_host_clang_path = parsed_arguments.explicit_host_clang_path.value_or(std::string{});
    const auto        default_compiler_path    = resolve_default_compiler_path(explicit_host_clang_path);

    std::unique_ptr<clang::tooling::CompilationDatabase> database;
    std::string                                          db_error;
    if (options.compilation_database) {
        database = clang::tooling::CompilationDatabase::loadFromDirectory(options.compilation_database->string(), db_error);
        if (!database) {
            gentest::codegen::log_err("gentest_codegen: failed to load compilation database at '{}': {}\n",
                                      options.compilation_database->string(), db_error);
            return 1;
        }
    } else {
        database = std::make_unique<clang::tooling::FixedCompilationDatabase>(".", std::vector<std::string>{});
    }

#if CLANG_VERSION_MAJOR < 21
    llvm::IntrusiveRefCntPtr<clang::DiagnosticOptions> diag_options;
#else
    clang::DiagnosticOptions diag_options;
#endif
    std::unique_ptr<clang::DiagnosticConsumer> diag_consumer;
#if CLANG_VERSION_MAJOR >= 21
    diag_consumer = std::make_unique<clang::TextDiagnosticPrinter>(llvm::errs(), diag_options, /*OwnsOutputStream=*/false);
#else
    diag_options  = new clang::DiagnosticOptions();
    diag_consumer = std::make_unique<clang::TextDiagnosticPrinter>(llvm::errs(), diag_options.get(), /*OwnsOutputStream=*/false);
#endif
    if (options.quiet_clang) {
        diag_consumer = std::make_unique<ErrorOnlyDiagnosticConsumer>(std::move(diag_consumer));
    }

    const auto        extra_args           = options.clang_args;
    const bool        need_resource_dir    = !has_resource_dir_arg(extra_args);
    const std::string default_resource_dir = need_resource_dir ? resolve_resource_dir(default_compiler_path) : std::string{};
    const bool        need_default_sysroot = !has_sysroot_arg(extra_args);
    const std::string default_sysroot      = need_default_sysroot ? resolve_default_sysroot() : std::string{};
    std::mutex        resource_dir_cache_mutex;
    std::unordered_map<std::string, std::string> resource_dir_cache;
    if (need_resource_dir && !default_resource_dir.empty()) {
        resource_dir_cache.emplace(default_compiler_path, default_resource_dir);
    }

    const auto resource_dir_for_compiler = [&](std::string_view compiler) -> std::string {
        if (!need_resource_dir) {
            return {};
        }
        std::string key = compiler.empty() ? default_compiler_path : std::string(compiler);
        if (!key.empty() && !is_clang_like_compiler(key)) {
            key = default_compiler_path;
        }
        {
            std::lock_guard<std::mutex> lk(resource_dir_cache_mutex);
            if (const auto it = resource_dir_cache.find(key); it != resource_dir_cache.end()) {
                return it->second;
            }
        }

        const std::string           resolved = resolve_resource_dir(key);
        std::lock_guard<std::mutex> lk(resource_dir_cache_mutex);
        return resource_dir_cache.emplace(key, resolved).first->second;
    };

    std::vector<TestCaseInfo>                    cases;
    std::vector<FixtureDeclInfo>                 fixtures;
    const bool                                   allow_includes = !options.tu_output_dir.empty();
    std::vector<gentest::codegen::MockClassInfo> mocks;
    std::vector<std::string>                     depfile_dependencies;

    const auto syntax_only_adjuster = clang::tooling::getClangSyntaxOnlyAdjuster();

    const std::string compdb_dir =
        options.compilation_database ? options.compilation_database->string() : std::filesystem::current_path().string();

    // These commands include CMake's synthetic BMI targets, which may be absent from the public compile database.
    std::vector<clang::tooling::CompileCommand> provider_commands;
    if (options.module_provider_compdb) {
        const auto path      = *options.module_provider_compdb / "compile_commands.json";
        const auto providers = clang::tooling::JSONCompilationDatabase::loadFromFile(path.string(), db_error,
                                                                                     clang::tooling::JSONCommandLineSyntax::AutoDetect);
        if (!providers) {
            gentest::codegen::log_err("gentest_codegen: failed to load module provider commands at '{}': {}\n", path.string(), db_error);
            return 1;
        }

        provider_commands = providers->getAllCompileCommands();
        for (auto &command : provider_commands) {
            auto &args       = command.CommandLine;
            command.Filename = normalize_compdb_lookup_path(command.Filename, command.Directory);
            args             = expand_compile_command_response_files(args, command.Directory);

            // The raw Ninja database lacks the driver-mode and target inference applied to the authored database.
            // Preserve the provider compiler's dialect before replacing it with host Clang for the scan and PCM build.
            if (const auto compiler = compiler_arg_index_for_resource_dir_probe(args)) {
                args.erase(args.begin(), args.begin() + static_cast<std::ptrdiff_t>(*compiler));
            }
            if (!args.empty()) {
                clang::tooling::addTargetAndModeForProgramName(args, args.front());
            }

            // Gentest builds its own host PCMs. A target compiler's module map may be stale or use an incompatible format.
            std::erase_if(args, is_cmake_module_map_response);
            std::ranges::replace(args, std::string_view{"--precompile"}, std::string_view{"-c"});
        }
        depfile_dependencies.push_back(path.generic_string());
    }

    class SnapshotCompilationDatabase final : public clang::tooling::CompilationDatabase {
      public:
        explicit SnapshotCompilationDatabase(std::unordered_map<std::string, std::vector<clang::tooling::CompileCommand>> commands_by_file)
            : commands_by_file_(std::move(commands_by_file)) {}

        std::vector<clang::tooling::CompileCommand> getCompileCommands(llvm::StringRef file_path) const override {
            const auto it = commands_by_file_.find(normalize_compdb_lookup_path(file_path.str()));
            if (it == commands_by_file_.end()) {
                return {};
            }
            return it->second;
        }

        std::vector<std::string> getAllFiles() const override {
            std::vector<std::string> files;
            files.reserve(commands_by_file_.size());
            for (const auto &[file, _] : commands_by_file_) {
                files.push_back(file);
            }
            return files;
        }

      private:
        std::unordered_map<std::string, std::vector<clang::tooling::CompileCommand>> commands_by_file_;
    };

    std::unordered_map<std::string, std::vector<clang::tooling::CompileCommand>> compile_commands_by_file;
    for (const auto &command : database->getAllCompileCommands()) {
        const std::string key = normalize_compdb_lookup_path(command.Filename, command.Directory);
        if (key.empty()) {
            continue;
        }
        compile_commands_by_file[key].push_back(command);
    }
    std::vector<std::string> compdb_files;
    compdb_files.reserve(compile_commands_by_file.size());
    for (const auto &[file, _] : compile_commands_by_file) {
        compdb_files.push_back(file);
    }

    auto get_expanded_compile_commands_for_file = [&](std::string_view file_path, bool allow_inferred = true) {
        std::vector<clang::tooling::CompileCommand> direct_commands;
        const auto                                  source_key = normalize_compdb_lookup_path(file_path);
        if (const auto direct_it = compile_commands_by_file.find(source_key); direct_it != compile_commands_by_file.end()) {
            direct_commands = direct_it->second;
        }
        if (allow_inferred && direct_commands.empty() && !options.tu_output_dir.empty()) {
            direct_commands = database->getCompileCommands(std::string(file_path));
        }
        for (auto &command : direct_commands) {
            command.CommandLine = expand_compile_command_response_files(command.CommandLine, command.Directory);
        }
        return direct_commands;
    };

    auto get_direct_compile_commands_for_source = [&](std::size_t idx) {
        if (options.header_declaration_registration) {
            const auto &registration_output = options.header_registration_outputs[idx];
            auto        slot_commands       = get_expanded_compile_commands_for_file(registration_output.string());
            for (auto &command : slot_commands) {
                command = retarget_compile_command(std::move(command), registration_output.string(), options.sources[idx]);
            }
            return slot_commands;
        }
        return get_expanded_compile_commands_for_file(options.sources[idx]);
    };

    auto build_augmented_scan_command_line = [&](const std::vector<clang::tooling::CompileCommand> &source_commands,
                                                 const std::vector<clang::tooling::CompileCommand> &direct_source_commands,
                                                 std::string_view original_source, std::string_view scan_source) {
        clang::tooling::CommandLineArguments command_line;
        if (!source_commands.empty()) {
            if (normalize_compdb_lookup_path(original_source, source_commands.front().Directory) ==
                normalize_compdb_lookup_path(scan_source, source_commands.front().Directory)) {
                command_line = source_commands.front().CommandLine;
            } else {
                command_line = retarget_compile_command(source_commands.front(), original_source, scan_source).CommandLine;
            }
        }

        std::string forced_compiler_path;
        if (!direct_source_commands.empty()) {
            const auto &driver_command = direct_source_commands.front().CommandLine;
            if (const auto compiler_index = compiler_arg_index_for_resource_dir_probe(driver_command); compiler_index.has_value()) {
                forced_compiler_path = driver_command[*compiler_index];
            }
        }

        return build_adjusted_command_line(command_line, scan_source, resource_dir_for_compiler, default_compiler_path, default_sysroot,
                                           extra_args, compdb_dir, {}, explicit_host_clang_path, forced_compiler_path, true);
    };

    auto get_compile_commands_for_source = [&](std::size_t idx, const std::vector<clang::tooling::CompileCommand> &direct_commands) {
        std::vector<clang::tooling::CompileCommand> commands;
        const auto                                  direct_include_search_paths =
            scan_include_search_paths_from_compile_commands(direct_commands, std::filesystem::path(options.sources[idx]));
        const bool source_is_module =
            named_module_name_from_source_file(
                std::filesystem::path(options.sources[idx]), direct_include_search_paths,
                build_augmented_scan_command_line(direct_commands, direct_commands, options.sources[idx], options.sources[idx]))
                .has_value();
        if (!options.tu_output_dir.empty() && source_is_module && has_explicit_module_wrapper_output(options, idx)) {
            const auto wrapper_path = options.module_wrapper_outputs[idx].string();
            const auto wrapper_key  = normalize_compdb_lookup_path(wrapper_path);
            const auto wrapper_it   = compile_commands_by_file.find(wrapper_key);
            if (wrapper_it != compile_commands_by_file.end()) {
                commands = wrapper_it->second;
            }
            for (auto &command : commands) {
                command = retarget_compile_command(std::move(command), wrapper_path, options.sources[idx]);
            }
        }
        if (commands.empty()) {
            commands = direct_commands;
        }
        return commands;
    };

    std::vector<std::vector<clang::tooling::CompileCommand>> direct_compile_commands(options.sources.size());
    std::vector<std::vector<clang::tooling::CompileCommand>> compile_commands(options.sources.size());
    std::vector<std::vector<std::filesystem::path>>          scan_include_search_paths(options.sources.size());
    std::vector<clang::tooling::CommandLineArguments>        scan_command_lines(options.sources.size());
    std::vector<std::string>                                 compile_context_fingerprints(options.sources.size());
    for (std::size_t i = 0; i < options.sources.size(); ++i) {
        if (options.header_declaration_registration) {
            const auto &registration_output = options.header_registration_outputs[i];
            auto        slot_commands       = get_expanded_compile_commands_for_file(registration_output.string());
            if (slot_commands.size() != 1) {
                gentest::codegen::log_err("gentest_codegen: input '{}': expected one compile command for '{}', found {}\n",
                                          i < options.compile_context_ids.size() ? options.compile_context_ids[i]
                                                                                 : fmt::format("slot {}", i),
                                          registration_output.string(), slot_commands.size());
                return 1;
            }

            compile_context_fingerprints[i] = semantic_compile_context_fingerprint(slot_commands.front(), registration_output.string());
            auto                                        source_candidates = get_expanded_compile_commands_for_file(options.sources[i]);
            std::vector<clang::tooling::CompileCommand> context_matches;
            for (auto &candidate : source_candidates) {
                if (semantic_compile_context_fingerprint(candidate, options.sources[i]) == compile_context_fingerprints[i]) {
                    context_matches.push_back(std::move(candidate));
                }
            }
            if (!context_matches.empty()) {
                std::ranges::sort(context_matches, [](const auto &lhs, const auto &rhs) {
                    return std::tie(lhs.Directory, lhs.CommandLine, lhs.Filename) < std::tie(rhs.Directory, rhs.CommandLine, rhs.Filename);
                });
                direct_compile_commands[i].push_back(std::move(context_matches.front()));
            } else {
                direct_compile_commands[i].push_back(
                    retarget_compile_command(slot_commands.front(), registration_output.string(), options.sources[i]));
            }
            const std::string scan_fingerprint =
                semantic_compile_context_fingerprint(direct_compile_commands[i].front(), options.sources[i]);
            if (scan_fingerprint != compile_context_fingerprints[i]) {
                gentest::codegen::log_err(
                    "gentest_codegen: input '{}': compiler settings changed while "
                    "retargeting '{}' to '{}': generated={}, scan={}\n",
                    i < options.compile_context_ids.size() ? options.compile_context_ids[i] : fmt::format("slot {}", i),
                    registration_output.string(), options.sources[i], compile_context_fingerprints[i], scan_fingerprint);
                return 1;
            }
        } else {
            direct_compile_commands[i] = get_direct_compile_commands_for_source(i);
        }
        compile_commands[i] = get_compile_commands_for_source(i, direct_compile_commands[i]);
        scan_include_search_paths[i] =
            scan_include_search_paths_from_compile_commands(compile_commands[i], std::filesystem::path(options.sources[i]));
        const auto &source_commands = compile_commands[i].empty() ? direct_compile_commands[i] : compile_commands[i];
        scan_command_lines[i] =
            build_augmented_scan_command_line(source_commands, direct_compile_commands[i], options.sources[i], options.sources[i]);
        if (options.header_declaration_registration) {
            std::string missing_token;
            if (!adjusted_scan_preserves_semantic_context(direct_compile_commands[i].front(), options.sources[i], scan_command_lines[i],
                                                          missing_token)) {
                const std::string_view     token          = missing_token;
                constexpr std::string_view operand_prefix = "operand=";
                const auto problem = token.starts_with(operand_prefix)
                                         ? fmt::format("the scan no longer treats '{}' as a filename", token.substr(operand_prefix.size()))
                                         : fmt::format("missing compiler argument '{}'", token);
                gentest::codegen::log_err("gentest_codegen: cannot scan '{}': {}\n", options.sources[i], problem);
                return 1;
            }
        }
    }
    std::vector<std::vector<clang::tooling::CompileCommand>> tool_compile_commands(options.sources.size());
    for (std::size_t i = 0; i < options.sources.size(); ++i) {
        if (!compile_commands[i].empty()) {
            tool_compile_commands[i] = compile_commands[i];
            // ClangTool inserts -fsyntax-only before the first "--" it sees.
            // Give it the compiler command so an env launcher's delimiter cannot intercept that option.
            for (auto &command : tool_compile_commands[i])
                unwrap_compiler_launcher(command.CommandLine);
            continue;
        }

        // Keep libTooling runnable when the compilation database loads but has
        // no entry for this source. The normal args_adjuster path still expands
        // this into the synthetic fallback invocation.
        clang::tooling::CompileCommand synthetic_command;
        synthetic_command.Directory = compdb_dir;
        synthetic_command.Filename  = options.sources[i];
        synthetic_command.CommandLine.emplace_back(kMissingCompdbSyntheticCommandMarker);
        tool_compile_commands[i].push_back(std::move(synthetic_command));
    }

    struct NamedModuleSourceInfo {
        std::size_t              source_index = 0;
        std::filesystem::path    source_path;
        std::string              module_name;
        std::vector<std::string> imported_modules;
        std::filesystem::path    pcm_path;
    };

    std::vector<NamedModuleSourceInfo>                        named_module_sources;
    std::unordered_map<std::string, std::size_t>              named_module_index_by_name;
    std::unordered_set<std::string>                           known_named_modules;
    std::vector<std::vector<std::string>>                     imported_named_modules_by_source(options.sources.size());
    std::unordered_map<std::string, std::vector<std::string>> resolved_scan_deps_module_args_by_source;

    auto register_named_module_source = [&](std::vector<NamedModuleSourceInfo>           &module_sources,
                                            std::unordered_map<std::string, std::size_t> &module_index_by_name,
                                            std::unordered_set<std::string> &module_names, std::size_t source_index,
                                            const std::filesystem::path &source_path, std::string module_name) {
        const std::size_t named_module_idx = module_sources.size();
        if (!module_index_by_name.emplace(module_name, named_module_idx).second) {
            gentest::codegen::log_err("gentest_codegen: duplicate named module declaration '{}' found in '{}'\n", module_name,
                                      source_path.string());
            return false;
        }
        module_sources.push_back(NamedModuleSourceInfo{
            .source_index = source_index,
            .source_path  = source_path,
            .module_name  = std::move(module_name),
        });
        module_names.insert(module_sources.back().module_name);
        return true;
    };

    bool        used_scan_deps = false;
    std::string scan_deps_error;
    if (options.clang_scan_deps_executable.has_value() && !options.header_declaration_registration) {
        std::vector<ScanDepsPreparedCommand> prepared_scan_deps_commands;
        prepared_scan_deps_commands.reserve(options.sources.size());

        bool can_run_scan_deps = true;
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            if (compile_commands[idx].empty()) {
                scan_deps_error   = fmt::format("no compilation database entry available for '{}'", options.sources[idx]);
                can_run_scan_deps = false;
                break;
            }

            const auto &source_commands = compile_commands[idx];

            std::string forced_compiler_path;
            if (!direct_compile_commands[idx].empty()) {
                const auto &driver_command = direct_compile_commands[idx].front().CommandLine;
                if (const auto compiler_index = compiler_arg_index_for_resource_dir_probe(driver_command); compiler_index.has_value()) {
                    forced_compiler_path = driver_command[*compiler_index];
                }
            }

            const auto scan_deps_command_line =
                expand_compile_command_response_files(source_commands.front().CommandLine, source_commands.front().Directory, false);
            auto adjusted_command = build_adjusted_command_line(scan_deps_command_line, options.sources[idx], resource_dir_for_compiler,
                                                                default_compiler_path, default_sysroot, extra_args, compdb_dir, {},
                                                                explicit_host_clang_path, forced_compiler_path, true);
            if (adjusted_command.empty() || !is_clang_like_compiler(adjusted_command.front())) {
                const std::string compiler_path = adjusted_command.empty() ? std::string{} : adjusted_command.front();
                scan_deps_error   = fmt::format("compiler '{}' for '{}' is not clang-like", compiler_path, options.sources[idx]);
                can_run_scan_deps = false;
                break;
            }

            prepared_scan_deps_commands.push_back(ScanDepsPreparedCommand{
                .source_file       = options.sources[idx],
                .output_file       = source_commands.front().Output,
                .working_directory = source_commands.front().Directory.empty() ? compdb_dir : source_commands.front().Directory,
                .command_line      = std::move(adjusted_command),
            });
        }

        if (can_run_scan_deps) {
            if (const auto scan_deps_results = run_clang_scan_deps(
                    prepared_scan_deps_commands,
                    options.clang_scan_deps_executable ? options.clang_scan_deps_executable->string() : std::string{}, scan_deps_error);
                scan_deps_results.has_value()) {
                std::vector<NamedModuleSourceInfo>                        scan_deps_named_module_sources;
                std::unordered_map<std::string, std::size_t>              scan_deps_named_module_index_by_name;
                std::unordered_set<std::string>                           scan_deps_known_named_modules;
                std::vector<std::vector<std::string>>                     scan_deps_imports(options.sources.size());
                std::unordered_map<std::string, std::vector<std::string>> scan_deps_module_args_by_source;
                std::vector<std::string>                                  scan_deps_module_names(options.sources.size());

                bool scan_deps_complete = true;
                for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
                    const std::string source_key = normalize_compdb_lookup_path(options.sources[idx]);
                    const auto        info_it    = scan_deps_results->find(source_key);
                    if (info_it == scan_deps_results->end()) {
                        scan_deps_error    = fmt::format("clang-scan-deps did not report dependency data for '{}'", options.sources[idx]);
                        scan_deps_complete = false;
                        break;
                    }

                    const auto &info                 = info_it->second;
                    std::string provided_module_name = info.provided_module_name;
                    if (provided_module_name.empty()) {
                        if (const auto source_scan_module_name = named_module_name_from_source_file(
                                std::filesystem::path{options.sources[idx]}, scan_include_search_paths[idx],
                                std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
                            source_scan_module_name.has_value()) {
                            provided_module_name = *source_scan_module_name;
                        }
                    }

                    if (!provided_module_name.empty()) {
                        if (!register_named_module_source(scan_deps_named_module_sources, scan_deps_named_module_index_by_name,
                                                          scan_deps_known_named_modules, idx, std::filesystem::path{options.sources[idx]},
                                                          provided_module_name)) {
                            return 1;
                        }
                        scan_deps_module_names[idx] = std::move(provided_module_name);
                    }
                    scan_deps_module_args_by_source.emplace(source_key, info.module_file_args);
                }

                if (scan_deps_complete) {
                    for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
                        const std::string source_key = normalize_compdb_lookup_path(options.sources[idx]);
                        const auto        info_it    = scan_deps_results->find(source_key);
                        if (info_it == scan_deps_results->end()) {
                            scan_deps_error = fmt::format("clang-scan-deps did not report dependency data for '{}'", options.sources[idx]);
                            scan_deps_complete = false;
                            break;
                        }

                        auto imports             = info_it->second.named_module_deps;
                        auto source_scan_imports = parse_imported_named_modules_from_source(
                            options.sources[idx], {}, scan_deps_module_names[idx], scan_include_search_paths[idx],
                            std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
                        if (const auto wrapped_source = resolve_wrapped_source_from_codegen_shim(options.sources[idx]);
                            wrapped_source.has_value()) {
                            auto wrapped_imports = parse_imported_named_modules_from_source(
                                *wrapped_source, {}, scan_deps_module_names[idx], scan_include_search_paths[idx],
                                std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
                            source_scan_imports.insert(source_scan_imports.end(), wrapped_imports.begin(), wrapped_imports.end());
                        }

                        imports.insert(imports.end(), source_scan_imports.begin(), source_scan_imports.end());

                        std::ranges::sort(imports);
                        const auto import_tail = std::ranges::unique(imports);
                        imports.erase(import_tail.begin(), import_tail.end());
                        scan_deps_imports[idx] = std::move(imports);
                    }
                }

                if (scan_deps_complete) {
                    named_module_sources                     = std::move(scan_deps_named_module_sources);
                    named_module_index_by_name               = std::move(scan_deps_named_module_index_by_name);
                    known_named_modules                      = std::move(scan_deps_known_named_modules);
                    imported_named_modules_by_source         = std::move(scan_deps_imports);
                    resolved_scan_deps_module_args_by_source = std::move(scan_deps_module_args_by_source);
                    used_scan_deps                           = true;
                    if (should_log_scan_deps_decisions()) {
                        gentest::codegen::log_err("gentest_codegen: info: using clang-scan-deps for named-module dependency discovery\n");
                    }
                }
            }
        }
    }

    if (!used_scan_deps) {
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            const auto  source_key      = normalize_compdb_lookup_path(options.sources[idx]);
            const auto &source_commands = compile_commands[idx].empty() ? direct_compile_commands[idx] : compile_commands[idx];
            if (source_commands.empty()) {
                continue;
            }
            const auto expanded_source_command =
                expand_compile_command_response_files(source_commands.front().CommandLine, source_commands.front().Directory, false);
            auto existing_module_args = collect_module_file_args_from_command_line(expanded_source_command);
            if (!existing_module_args.empty()) {
                resolved_scan_deps_module_args_by_source[source_key] = normalize_module_file_args(std::move(existing_module_args));
            }
        }

        named_module_sources.reserve(options.sources.size());
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            const std::filesystem::path source_path{options.sources[idx]};
            const auto                  module_name = named_module_name_from_source_file(
                source_path, scan_include_search_paths[idx],
                std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
            if (!module_name.has_value()) {
                continue;
            }

            if (!register_named_module_source(named_module_sources, named_module_index_by_name, known_named_modules, idx, source_path,
                                              *module_name)) {
                return 1;
            }
        }

        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            std::string current_module_name;
            if (const auto module_it =
                    std::ranges::find_if(named_module_sources, [&](const NamedModuleSourceInfo &info) { return info.source_index == idx; });
                module_it != named_module_sources.end()) {
                current_module_name = module_it->module_name;
            }
            auto imports = parse_imported_named_modules_from_source(
                options.sources[idx], {}, current_module_name, scan_include_search_paths[idx],
                std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
            if (const auto wrapped_source = resolve_wrapped_source_from_codegen_shim(options.sources[idx]); wrapped_source.has_value()) {
                auto wrapped_imports = parse_imported_named_modules_from_source(
                    *wrapped_source, {}, current_module_name, scan_include_search_paths[idx],
                    std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
                imports.insert(imports.end(), wrapped_imports.begin(), wrapped_imports.end());
            }
            std::ranges::sort(imports);
            const auto import_tail = std::ranges::unique(imports);
            imports.erase(import_tail.begin(), import_tail.end());
            imported_named_modules_by_source[idx] = std::move(imports);
            if (should_log_module_import_resolution()) {
                gentest::codegen::log_err("gentest_codegen: source-scanned module imports for '{}':\n", options.sources[idx]);
                for (const auto &import_name : imported_named_modules_by_source[idx]) {
                    gentest::codegen::log_err("  {}\n", import_name);
                }
            }
        }
    }

    const bool source_scan_found_named_imports =
        std::ranges::any_of(imported_named_modules_by_source, [](const auto &imports) { return !imports.empty(); });
    if (!used_scan_deps &&
        (!named_module_sources.empty() || (source_scan_found_named_imports && !options.header_declaration_registration))) {
        if (!scan_deps_error.empty()) {
            gentest::codegen::log_err("gentest_codegen: failed to resolve named-module dependencies via clang-scan-deps: {}\n",
                                      scan_deps_error);
        } else {
            gentest::codegen::log_err_raw(
                "gentest_codegen: named-module codegen requires clang-scan-deps; pass --clang-scan-deps <path> or configure the "
                "build integration with the host LLVM scanner\n");
        }
        return 1;
    }
    if (!used_scan_deps && options.clang_scan_deps_executable.has_value() && !scan_deps_error.empty() && should_log_scan_deps_decisions()) {
        gentest::codegen::log_err("gentest_codegen: info: skipping clang-scan-deps for named-module dependency discovery ({}); "
                                  "no named modules in this run\n",
                                  scan_deps_error);
    }

    for (auto &module_source : named_module_sources) {
        module_source.imported_modules = imported_named_modules_by_source[module_source.source_index];
    }
    std::unordered_map<std::string, std::string> module_interface_names_by_source;
    module_interface_names_by_source.reserve(named_module_sources.size());
    std::unordered_set<std::string> module_interface_sources;
    module_interface_sources.reserve(named_module_sources.size());
    for (const auto &module_source : named_module_sources) {
        module_interface_sources.insert(options.sources[module_source.source_index]);
        module_interface_names_by_source.emplace(options.sources[module_source.source_index], module_source.module_name);
    }
    if (!options.module_registration_outputs.empty()) {
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            const std::filesystem::path source_path{options.sources[idx]};
            const auto                  shape =
                inspect_module_source_shape(source_path, scan_include_search_paths[idx],
                                            std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
            if (!shape.module_name.has_value()) {
                gentest::codegen::log_err("gentest_codegen: module registration input '{}' is not a named module source\n",
                                          options.sources[idx]);
                return 1;
            }
            if (!shape.exported_module_declaration) {
                gentest::codegen::log_err(
                    "gentest_codegen: module registration input '{}' is a module implementation unit; module registration "
                    "requires a primary module interface unit\n",
                    options.sources[idx]);
                return 1;
            }
            if (shape.module_name->find(':') != std::string::npos) {
                gentest::codegen::log_err(
                    "gentest_codegen: module registration input '{}' declares module partition '{}'; partitions are not supported by "
                    "module registration\n",
                    options.sources[idx], *shape.module_name);
                return 1;
            }
            if (shape.has_private_module_fragment) {
                gentest::codegen::log_err(
                    "gentest_codegen: module registration input '{}' contains a private module fragment; private module fragments cannot "
                    "be registered by a separate importer translation unit\n",
                    options.sources[idx]);
                return 1;
            }
            const auto module_it = module_interface_names_by_source.find(options.sources[idx]);
            if (module_it != module_interface_names_by_source.end() && module_it->second != *shape.module_name) {
                gentest::codegen::log_err(
                    "gentest_codegen: inconsistent module classification for '{}': scan-deps reported '{}', source scan reported '{}'\n",
                    options.sources[idx], module_it->second, *shape.module_name);
                return 1;
            }
            module_interface_sources.insert(options.sources[idx]);
            module_interface_names_by_source[options.sources[idx]] = *shape.module_name;
        }
    }
    if (!options.mock_aggregate_module_path.empty()) {
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            const auto &source = options.sources[idx];
            const auto  shape =
                inspect_module_source_shape(std::filesystem::path{source}, scan_include_search_paths[idx],
                                            std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
            if (!shape.module_name.has_value()) {
                gentest::codegen::log_err("gentest_codegen: mock aggregate module '{}' input '{}' is not a named module source\n",
                                          options.mock_aggregate_module_name, source);
                return 1;
            }
            if (!shape.exported_module_declaration) {
                gentest::codegen::log_err(
                    "gentest_codegen: mock aggregate module '{}' input '{}' is a module implementation unit; aggregate module outputs "
                    "require primary module interface units\n",
                    options.mock_aggregate_module_name, source);
                return 1;
            }
            if (shape.module_name->find(':') != std::string::npos) {
                gentest::codegen::log_err(
                    "gentest_codegen: mock aggregate module '{}' input '{}' declares module partition '{}'; partitions are not supported "
                    "by aggregate module outputs\n",
                    options.mock_aggregate_module_name, source, *shape.module_name);
                return 1;
            }
            if (shape.has_private_module_fragment) {
                gentest::codegen::log_err(
                    "gentest_codegen: mock aggregate module '{}' input '{}' contains a private module fragment; private module fragments "
                    "cannot be re-exported through aggregate module outputs\n",
                    options.mock_aggregate_module_name, source);
                return 1;
            }
            const auto module_it = module_interface_names_by_source.find(source);
            if (module_it != module_interface_names_by_source.end() && module_it->second != *shape.module_name) {
                gentest::codegen::log_err(
                    "gentest_codegen: inconsistent module classification for '{}': scan-deps reported '{}', source scan reported '{}'\n",
                    source, module_it->second, *shape.module_name);
                return 1;
            }
            module_interface_sources.insert(source);
            module_interface_names_by_source[source] = *shape.module_name;
        }
    }

    std::unordered_map<std::string, std::vector<std::string>> extra_module_args_by_source;
    for (const auto &[source_key, module_args] : resolved_scan_deps_module_args_by_source) {
        std::vector<std::string> filtered_args;
        filtered_args.reserve(module_args.size());
        for (const auto &arg : module_args) {
            const auto module_name = named_module_from_module_file_arg(arg);
            if (module_name.has_value() && named_module_index_by_name.contains(std::string(*module_name))) {
                continue;
            }
            filtered_args.push_back(arg);
        }
        filtered_args = normalize_module_file_args(std::move(filtered_args));
        if (!filtered_args.empty()) {
            extra_module_args_by_source.emplace(source_key, std::move(filtered_args));
        }
    }
    for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
        const auto &source_commands = compile_commands[idx].empty() ? direct_compile_commands[idx] : compile_commands[idx];
        if (source_commands.empty()) {
            continue;
        }

        const auto expanded_source_command =
            expand_compile_command_response_files(source_commands.front().CommandLine, source_commands.front().Directory, false);
        auto existing_module_args = collect_module_file_args_from_command_line(expanded_source_command);
        if (existing_module_args.empty()) {
            continue;
        }

        std::vector<std::string> external_module_args;
        external_module_args.reserve(existing_module_args.size());
        for (const auto &arg : existing_module_args) {
            const auto module_name = named_module_from_module_file_arg(arg);
            if (module_name.has_value() && named_module_index_by_name.contains(std::string(*module_name))) {
                continue;
            }
            external_module_args.push_back(arg);
        }
        if (external_module_args.empty()) {
            continue;
        }

        const std::string source_key  = normalize_compdb_lookup_path(options.sources[idx]);
        auto             &merged_args = extra_module_args_by_source[source_key];
        merged_args.insert(merged_args.end(), external_module_args.begin(), external_module_args.end());
        merged_args = normalize_module_file_args(std::move(merged_args));
    }

    const bool has_any_named_module_imports =
        std::ranges::any_of(imported_named_modules_by_source, [](const auto &imports) { return !imports.empty(); });

    if (options.header_declaration_registration && has_any_named_module_imports) {
        gentest::codegen::log_err_raw("gentest_codegen: header registration does not support sources with active named-module imports. "
                                      "Use MODULE_REGISTRATION for tests declared in a named module.\n");
        return 1;
    }

    std::string                        module_generator;
    std::map<std::string, std::string> module_snapshots;
    ModuleScratchDirectory             module_scratch;
    if (!named_module_sources.empty() || has_any_named_module_imports) {
        const std::filesystem::path module_cache_dir = module_scratch.get(options);
        if (module_cache_dir.empty()) {
            return 1;
        }
        for (auto &module_source : named_module_sources) {
            module_source.pcm_path = module_cache_dir / fmt::format("m_{:04d}_{}.pcm", static_cast<unsigned>(module_source.source_index),
                                                                    stable_hash_hex(module_source.module_name));
        }

        struct ModuleResolutionContext {
            std::string                          owner_key;
            std::vector<std::filesystem::path>   include_search_paths;
            clang::tooling::CommandLineArguments command_line;
            std::string                          working_directory;
            std::string                          forced_compiler_path;
        };

        struct ExternalNamedModuleSourceInfo {
            std::filesystem::path    source_path;
            std::vector<std::string> imported_modules;
            std::vector<std::string> scan_deps_module_args;
            ModuleResolutionContext  resolution_context;
            std::filesystem::path    pcm_path;
        };
        using ExternalModuleCacheKey = std::pair<std::string, std::string>;
        std::map<ExternalModuleCacheKey, ExternalNamedModuleSourceInfo> external_named_module_sources;

        enum class ModuleBuildState {
            NotStarted,
            Building,
            Built,
            Failed,
        };
        std::vector<ModuleBuildState>                      module_build_states(named_module_sources.size(), ModuleBuildState::NotStarted);
        std::map<ExternalModuleCacheKey, ModuleBuildState> external_module_build_states;
        // External modules are resolved per importing source; when several importers lead
        // to the same precompile, they share its PCM.
        std::map<std::string, std::filesystem::path> external_pcm_by_identity;
        // Resolve candidates per importer, but scan identical provider commands only once per invocation.
        std::map<ScanDepsPreparedCommand, ScanDepsSourceInfo> external_scans;
        bool                                                  external_scan_deps_hard_failure = false;

        auto note_external_scan_deps_failure = [&](std::string_view module_name, const std::filesystem::path &candidate,
                                                   std::string_view detail) {
            if (external_scan_deps_hard_failure) {
                return;
            }
            external_scan_deps_hard_failure = true;
            gentest::codegen::log_err("gentest_codegen: failed to resolve external named module '{}' via clang-scan-deps for '{}': {}\n",
                                      module_name, candidate.string(), detail.empty() ? std::string_view{"unknown error"} : detail);
        };

        auto append_preserved_scan_deps_module_args = [&](std::span<const std::string> scan_deps_module_args,
                                                          std::vector<std::string>    &module_file_args) {
            for (const auto &arg : scan_deps_module_args) {
                const auto module_name = named_module_from_module_file_arg(arg);
                if (module_name.has_value() && named_module_index_by_name.contains(std::string(*module_name))) {
                    continue;
                }
                module_file_args.push_back(arg);
            }
        };

        auto collect_existing_external_module_file_args = [&](std::string_view source_key, std::vector<std::string> &module_file_args) {
            if (const auto existing_args = resolved_scan_deps_module_args_by_source.find(std::string(source_key));
                existing_args != resolved_scan_deps_module_args_by_source.end()) {
                append_preserved_scan_deps_module_args(existing_args->second, module_file_args);
            }
        };

        auto make_resolution_context_for_source_index = [&](std::size_t source_index) {
            ModuleResolutionContext context;
            context.owner_key                  = normalize_compdb_lookup_path(options.sources[source_index]);
            context.include_search_paths       = scan_include_search_paths[source_index];
            const auto &direct_source_commands = direct_compile_commands[source_index];
            const auto &source_commands = compile_commands[source_index].empty() ? direct_source_commands : compile_commands[source_index];
            context.working_directory   = source_commands.empty() ? compdb_dir : source_commands.front().Directory;
            if (!source_commands.empty()) {
                context.command_line = source_commands.front().CommandLine;
            }
            if (!direct_source_commands.empty()) {
                const auto &driver_command = direct_source_commands.front().CommandLine;
                if (const auto compiler_index = compiler_arg_index_for_resource_dir_probe(driver_command); compiler_index.has_value()) {
                    context.forced_compiler_path = driver_command[*compiler_index];
                }
            }
            return context;
        };

        std::function<const ExternalNamedModuleSourceInfo *(std::string_view, const ModuleResolutionContext &)>
            resolve_external_named_module_source =
                [&](std::string_view module_name, const ModuleResolutionContext &context) -> const ExternalNamedModuleSourceInfo * {
            const ExternalModuleCacheKey cache_key{std::string(module_name), context.owner_key};
            if (const auto existing = external_named_module_sources.find(cache_key); existing != external_named_module_sources.end()) {
                return &existing->second;
            }

            std::unordered_set<std::string> attempted_candidates;
            auto                            try_candidate =
                [&](const std::filesystem::path &candidate, const std::vector<clang::tooling::CompileCommand> &candidate_driver_commands,
                    const std::vector<std::filesystem::path>          &candidate_include_search_paths,
                    const std::vector<clang::tooling::CompileCommand> &candidate_source_commands) -> const ExternalNamedModuleSourceInfo * {
                const std::string candidate_key = normalize_compdb_lookup_path(candidate.string());
                if (candidate_key.empty() || !attempted_candidates.insert(candidate_key).second) {
                    return nullptr;
                }
                if (!std::filesystem::exists(candidate)) {
                    return nullptr;
                }

                // Imported CMake module targets may have no compile-database
                // entry. Borrow and retarget the importer's context for all
                // preprocessing probes, not just the later PCM build.
                auto source_commands = candidate_source_commands;
                if (source_commands.empty() && !candidate_driver_commands.empty()) {
                    source_commands.push_back(
                        retarget_compile_command(candidate_driver_commands.front(), context.owner_key, candidate.string()));
                }
                const auto discovered_name = named_module_name_from_source_file(
                    candidate, candidate_include_search_paths,
                    build_augmented_scan_command_line(source_commands, candidate_driver_commands, candidate.string(), candidate.string()));
                if (should_log_module_import_resolution()) {
                    gentest::codegen::log_err("gentest_codegen: explicit candidate '{}' discovered as '{}'\n", candidate.string(),
                                              discovered_name.value_or(std::string{"<none>"}));
                }
                if (!discovered_name.has_value() || *discovered_name != module_name) {
                    return nullptr;
                }

                std::vector<std::string>             imported_modules;
                std::vector<std::string>             external_scan_deps_module_args;
                clang::tooling::CommandLineArguments external_command_line = context.command_line;
                std::string external_working_directory    = context.working_directory.empty() ? compdb_dir : context.working_directory;
                std::string external_forced_compiler_path = context.forced_compiler_path;
                bool        external_scan_deps_succeeded  = false;
                if (!source_commands.empty()) {
                    external_command_line      = source_commands.front().CommandLine;
                    external_working_directory = source_commands.front().Directory.empty() ? compdb_dir : source_commands.front().Directory;
                }
                if (!candidate_driver_commands.empty()) {
                    const auto &driver_command = candidate_driver_commands.front().CommandLine;
                    if (const auto compiler_index = compiler_arg_index_for_resource_dir_probe(driver_command); compiler_index.has_value()) {
                        external_forced_compiler_path = driver_command[*compiler_index];
                    }
                }
                if (used_scan_deps) {
                    std::optional<clang::tooling::CompileCommand> external_scan_command;
                    if (!source_commands.empty()) {
                        external_scan_command = source_commands.front();
                    } else if (!candidate_driver_commands.empty()) {
                        external_scan_command =
                            retarget_compile_command(candidate_driver_commands.front(), context.owner_key, candidate.string());
                    }

                    if (external_scan_command.has_value()) {
                        external_command_line = external_scan_command->CommandLine;
                        external_working_directory =
                            external_scan_command->Directory.empty() ? compdb_dir : external_scan_command->Directory;
                        const auto external_scan_deps_command_line = expand_compile_command_response_files(
                            external_scan_command->CommandLine, external_scan_command->Directory, false);
                        auto adjusted_scan_deps_command = build_adjusted_command_line(
                            external_scan_deps_command_line, candidate.string(), resource_dir_for_compiler, default_compiler_path,
                            default_sysroot, extra_args, compdb_dir, {}, explicit_host_clang_path, external_forced_compiler_path, true);
                        ScanDepsPreparedCommand scan{
                            .source_file       = candidate.string(),
                            .output_file       = external_scan_command->Output,
                            .working_directory = external_working_directory,
                            .command_line      = std::move(adjusted_scan_deps_command),
                        };
                        auto found = external_scans.find(scan);
                        if (found == external_scans.end()) {
                            std::string error;
                            auto        results = run_clang_scan_deps(
                                std::span{&scan, 1},
                                options.clang_scan_deps_executable ? options.clang_scan_deps_executable->string() : std::string{}, error);
                            if (!results || !results->contains(candidate_key)) {
                                note_external_scan_deps_failure(
                                    module_name, candidate,
                                    results ? "clang-scan-deps produced no result for the external module source" : error);
                                return nullptr;
                            }
                            found = external_scans.emplace(std::move(scan), std::move(results->at(candidate_key))).first;
                        }

                        external_scan_deps_succeeded = true;
                        imported_modules             = found->second.named_module_deps;
                        std::erase(imported_modules, std::string(module_name));
                        external_scan_deps_module_args = found->second.module_file_args;

                        // Includes read while building an external PCM do not reach the importer's PPCallbacks.
                        for (const auto &file : found->second.file_deps) {
                            depfile_dependencies.push_back((std::filesystem::path{external_working_directory} / file).generic_string());
                        }
                    } else {
                        note_external_scan_deps_failure(module_name, candidate,
                                                        "no compilation context is available for the external module source");
                        return nullptr;
                    }
                }
                if (!external_scan_deps_succeeded) {
                    if (used_scan_deps) {
                        note_external_scan_deps_failure(module_name, candidate, "clang-scan-deps did not provide module dependency data");
                        return nullptr;
                    }
                }

                auto source_scanned_imports = parse_imported_named_modules_from_source(
                    candidate, {}, std::string_view(*discovered_name), candidate_include_search_paths,
                    build_augmented_scan_command_line(source_commands, candidate_driver_commands, candidate.string(), candidate.string()));
                if (const auto wrapped_source = resolve_wrapped_source_from_codegen_shim(candidate.string()); wrapped_source.has_value()) {
                    auto wrapped_imports = parse_imported_named_modules_from_source(
                        *wrapped_source, {}, std::string_view(*discovered_name), candidate_include_search_paths,
                        build_augmented_scan_command_line(source_commands, candidate_driver_commands, candidate.string(),
                                                          candidate.string()));
                    source_scanned_imports.insert(source_scanned_imports.end(), wrapped_imports.begin(), wrapped_imports.end());
                }

                if (!external_scan_deps_succeeded) {
                    imported_modules = std::move(source_scanned_imports);
                } else {
                    imported_modules.insert(imported_modules.end(), source_scanned_imports.begin(), source_scanned_imports.end());
                }
                std::erase(imported_modules, std::string(module_name));
                std::ranges::sort(imported_modules);
                const auto import_tail = std::ranges::unique(imported_modules);
                imported_modules.erase(import_tail.begin(), import_tail.end());
                external_scan_deps_module_args = normalize_module_file_args(std::move(external_scan_deps_module_args));

                auto [it, _] = external_named_module_sources.emplace(
                    cache_key, ExternalNamedModuleSourceInfo{
                                   .source_path           = candidate,
                                   .imported_modules      = std::move(imported_modules),
                                   .scan_deps_module_args = std::move(external_scan_deps_module_args),
                                   .resolution_context =
                                       ModuleResolutionContext{
                                           .owner_key            = normalize_compdb_lookup_path(candidate.string()),
                                           .include_search_paths = candidate_include_search_paths,
                                           .command_line         = std::move(external_command_line),
                                           .working_directory    = std::move(external_working_directory),
                                           .forced_compiler_path = std::move(external_forced_compiler_path),
                                       },
                                   .pcm_path = module_cache_dir / fmt::format("ext_{}_{}_{}.pcm", stable_hash_hex(context.owner_key),
                                                                              stable_hash_hex(module_name),
                                                                              stable_hash_hex(candidate.generic_string())),
                               });
                return &it->second;
            };

            // Search only the linked providers first. The same source can be built by several targets with different flags.
            for (const auto &command : provider_commands) {
                attempted_candidates.erase(command.Filename);
                const std::vector<clang::tooling::CompileCommand> commands{command};
                const std::filesystem::path                       candidate{command.Filename};
                const auto includes = scan_include_search_paths_from_compile_commands(commands, candidate);
                if (const auto *resolved = try_candidate(candidate, commands, includes, commands)) {
                    return resolved;
                }
            }

            auto try_explicit_candidate_paths =
                [&](std::string_view                          mapping_name,
                    const std::vector<std::filesystem::path> &candidate_paths) -> const ExternalNamedModuleSourceInfo * {
                if (should_log_module_import_resolution()) {
                    gentest::codegen::log_err("gentest_codegen: resolving external module '{}' via explicit mapping '{}'\n", module_name,
                                              mapping_name);
                }
                std::vector<clang::tooling::CompileCommand> context_commands;
                if (!context.command_line.empty()) {
                    context_commands.emplace_back(context.working_directory, std::string{}, context.command_line, std::string{});
                }
                for (const auto &candidate_path : candidate_paths) {
                    const std::filesystem::path &candidate = candidate_path;
                    // An inferred command can belong to an unrelated target lacking the imported module's include paths.
                    auto candidate_direct_commands = get_expanded_compile_commands_for_file(candidate.string(), /*allow_inferred=*/false);
                    std::vector<clang::tooling::CompileCommand> empty_candidate_source_commands;
                    const auto                                 &candidate_driver_commands =
                        candidate_direct_commands.empty() ? context_commands : candidate_direct_commands;
                    const auto &candidate_source_commands =
                        candidate_direct_commands.empty() ? empty_candidate_source_commands : candidate_direct_commands;
                    const auto candidate_include_search_paths =
                        candidate_direct_commands.empty()
                            ? context.include_search_paths
                            : scan_include_search_paths_from_compile_commands(candidate_source_commands, candidate);
                    if (const auto *resolved =
                            try_candidate(candidate, candidate_driver_commands, candidate_include_search_paths, candidate_source_commands);
                        resolved != nullptr) {
                        if (should_log_module_import_resolution()) {
                            gentest::codegen::log_err("gentest_codegen: resolved external module '{}' -> '{}'\n", module_name,
                                                      candidate.string());
                        }
                        return resolved;
                    }
                }
                return nullptr;
            };

            if (const auto explicit_it = options.explicit_module_sources_by_name.find(std::string(module_name));
                explicit_it != options.explicit_module_sources_by_name.end()) {
                if (const auto *resolved = try_explicit_candidate_paths(module_name, explicit_it->second); resolved != nullptr) {
                    return resolved;
                }
            }
            for (const auto &[mapped_module_name, candidate_paths] : options.explicit_module_sources_by_name) {
                if (mapped_module_name == module_name) {
                    continue;
                }
                if (const auto *resolved = try_explicit_candidate_paths(mapped_module_name, candidate_paths); resolved != nullptr) {
                    return resolved;
                }
            }

            for (const auto &candidate_key : compdb_files) {
                const std::filesystem::path candidate{candidate_key};
                if (!std::filesystem::exists(candidate)) {
                    continue;
                }
                auto candidate_commands = get_expanded_compile_commands_for_file(candidate.string());
                if (candidate_commands.empty()) {
                    continue;
                }
                const auto candidate_include_search_paths = scan_include_search_paths_from_compile_commands(candidate_commands, candidate);
                if (const auto *resolved = try_candidate(candidate, candidate_commands, candidate_include_search_paths, candidate_commands);
                    resolved != nullptr) {
                    return resolved;
                }
            }

            for (const auto &include_dir : context.include_search_paths) {
                for (const auto &candidate : candidate_external_module_interface_paths(include_dir, module_name)) {
                    auto candidate_direct_commands = get_expanded_compile_commands_for_file(candidate.string(), /*allow_inferred=*/false);
                    std::vector<clang::tooling::CompileCommand> context_commands;
                    std::vector<clang::tooling::CompileCommand> empty_candidate_source_commands;
                    if (!context.command_line.empty()) {
                        context_commands.emplace_back(context.working_directory, candidate.string(), context.command_line, std::string{});
                    }
                    const auto &candidate_driver_commands =
                        candidate_direct_commands.empty() ? context_commands : candidate_direct_commands;
                    const auto &candidate_source_commands =
                        candidate_direct_commands.empty() ? empty_candidate_source_commands : candidate_direct_commands;
                    const auto candidate_include_search_paths =
                        candidate_direct_commands.empty()
                            ? context.include_search_paths
                            : scan_include_search_paths_from_compile_commands(candidate_source_commands, candidate);
                    if (const auto *resolved =
                            try_candidate(candidate, candidate_driver_commands, candidate_include_search_paths, candidate_source_commands);
                        resolved != nullptr) {
                        return resolved;
                    }
                }
            }
            return nullptr;
        };

        std::function<bool(std::string_view, const ModuleResolutionContext &, std::vector<std::string> &)> append_module_arg_for_import;
        std::function<bool(std::string_view, const ModuleResolutionContext &, std::vector<std::string> &,
                           std::unordered_set<std::string> &)>
                                                                               append_transitive_module_args_for_import;
        std::function<bool(std::string_view, const ModuleResolutionContext &)> build_external_named_module_pcm;

        std::function<bool(std::size_t)> build_named_module_pcm = [&](std::size_t module_list_idx) -> bool {
            auto &state = module_build_states[module_list_idx];
            if (state == ModuleBuildState::Built) {
                return true;
            }
            if (state == ModuleBuildState::Failed) {
                return false;
            }
            if (state == ModuleBuildState::Building) {
                gentest::codegen::log_err("gentest_codegen: cycle detected while precompiling named module '{}'\n",
                                          named_module_sources[module_list_idx].module_name);
                state = ModuleBuildState::Failed;
                return false;
            }

            state                                   = ModuleBuildState::Building;
            auto                    &module_source  = named_module_sources[module_list_idx];
            const auto               module_context = make_resolution_context_for_source_index(module_source.source_index);
            std::vector<std::string> module_file_args;
            collect_existing_external_module_file_args(normalize_compdb_lookup_path(module_source.source_path.string()), module_file_args);
            module_file_args.reserve(module_source.imported_modules.size());
            std::unordered_set<std::string> visited_module_imports;
            for (const auto &import_name : module_source.imported_modules) {
                if (!append_transitive_module_args_for_import(import_name, module_context, module_file_args, visited_module_imports)) {
                    state = ModuleBuildState::Failed;
                    return false;
                }
            }
            module_file_args = normalize_module_file_args(std::move(module_file_args));

            const auto &direct_source_commands = direct_compile_commands[module_source.source_index];
            const auto &source_commands        = compile_commands[module_source.source_index].empty()
                                                     ? direct_source_commands
                                                     : compile_commands[module_source.source_index];
            std::string forced_compiler_path;
            if (!direct_source_commands.empty()) {
                const auto &driver_command = direct_source_commands.front().CommandLine;
                if (const auto compiler_index = compiler_arg_index_for_resource_dir_probe(driver_command); compiler_index.has_value()) {
                    forced_compiler_path = driver_command[*compiler_index];
                }
            }
            const auto adjusted_command = build_adjusted_command_line(
                source_commands.empty() ? clang::tooling::CommandLineArguments{} : source_commands.front().CommandLine,
                module_source.source_path.string(), resource_dir_for_compiler, default_compiler_path, default_sysroot, extra_args,
                compdb_dir, module_file_args, explicit_host_clang_path, forced_compiler_path);
            const auto precompile_command = build_module_precompile_command(
                adjusted_command, module_source.source_path.string(),
                source_commands.empty() ? compdb_dir : source_commands.front().Directory, module_source.pcm_path, true);
            if (!execute_module_precompile(precompile_command, module_source.module_name, module_source.source_path.string(),
                                           module_source.pcm_path,
                                           source_commands.empty() ? compdb_dir : source_commands.front().Directory)) {
                state = ModuleBuildState::Failed;
                return false;
            }

            state = ModuleBuildState::Built;
            return true;
        };

#if defined(__linux__)
        if (!options.module_registration_outputs.empty() && options.reuse_modules)
            module_generator = gentest::codegen::DiscoveryCache::generator_id(argv[0]);
#endif
        build_external_named_module_pcm = [&](std::string_view module_name, const ModuleResolutionContext &context) -> bool {
            const ExternalModuleCacheKey cache_key{std::string(module_name), context.owner_key};
            auto                        &state = external_module_build_states[cache_key];
            if (state == ModuleBuildState::Built) {
                return true;
            }
            if (state == ModuleBuildState::Failed) {
                return false;
            }
            if (state == ModuleBuildState::Building) {
                gentest::codegen::log_err("gentest_codegen: cycle detected while precompiling external named module '{}'\n", module_name);
                state = ModuleBuildState::Failed;
                return false;
            }

            const ExternalNamedModuleSourceInfo *module_source = nullptr;
            module_source                                      = resolve_external_named_module_source(module_name, context);
            if (module_source == nullptr) {
                if (external_scan_deps_hard_failure) {
                    state = ModuleBuildState::Failed;
                    return false;
                }
                external_module_build_states.erase(cache_key);
                return true;
            }

            state = ModuleBuildState::Building;
            std::vector<std::string> module_file_args;
            module_file_args.reserve(module_source->imported_modules.size());
            for (const auto &import_name : module_source->imported_modules) {
                if (!append_module_arg_for_import(import_name, module_source->resolution_context, module_file_args)) {
                    state = ModuleBuildState::Failed;
                    return false;
                }
            }
            module_file_args = normalize_module_file_args(std::move(module_file_args));

            clang::tooling::CommandLineArguments external_command_line      = module_source->resolution_context.command_line;
            std::string                          external_working_directory = module_source->resolution_context.working_directory.empty()
                                                                                  ? compdb_dir
                                                                                  : module_source->resolution_context.working_directory;
            const auto                           adjusted_command =
                build_adjusted_command_line(external_command_line, module_source->source_path.string(), resource_dir_for_compiler,
                                            default_compiler_path, default_sysroot, extra_args, compdb_dir, module_file_args,
                                            explicit_host_clang_path, module_source->resolution_context.forced_compiler_path);
            const auto precompile_command = build_module_precompile_command(adjusted_command, module_source->source_path.string(),
                                                                            external_working_directory, module_source->pcm_path, true);
            const std::string identity    = precompile_identity(precompile_command, external_working_directory, module_source->pcm_path);
            if (const auto built = external_pcm_by_identity.find(identity); built != external_pcm_by_identity.end()) {
                external_named_module_sources.at(cache_key).pcm_path = built->second;
                state                                                = ModuleBuildState::Built;
                return true;
            }

            // CMake already compiled this leaf module before discovery. Leave host
            // precompilation in charge of all other providers and custom contexts.
            if (module_name == "gentest" && module_source->imported_modules.empty() && !options.cmake_module_map.empty() &&
                !options.reuse_modules && explicit_host_clang_path.empty() && !options.module_registration_outputs.empty()) {
                for (const auto &provider : provider_commands) {
                    if (provider.Filename != module_source->resolution_context.owner_key ||
                        provider.Directory != external_working_directory || provider.CommandLine != external_command_line ||
                        precompile_command.empty() || provider.CommandLine.empty() ||
                        precompile_command.front() != provider.CommandLine.front()) {
                        continue;
                    }
                    if (const auto bmi = shared_gentest_bmi(options.cmake_module_map, provider)) {
                        external_named_module_sources.at(cache_key).pcm_path = *bmi;
                        external_pcm_by_identity.emplace(identity, *bmi);
                        depfile_dependencies.push_back(bmi->generic_string());
                        if (const auto log = get_env_value("GENTEST_CODEGEN_LOG_PRECOMPILE"); log && *log != "0") {
                            gentest::codegen::log_err("gentest_codegen: using CMake module 'gentest' from '{}'\n", bmi->string());
                        }
                        state = ModuleBuildState::Built;
                        return true;
                    }
                }
            }

            std::string snapshot_id;
            const bool  cacheable = module_name == "gentest" && module_source->imported_modules.empty();
            if (!execute_module_precompile(precompile_command, module_name, module_source->source_path.string(), module_source->pcm_path,
                                           external_working_directory, cacheable ? std::string_view{module_generator} : std::string_view{},
                                           &snapshot_id)) {
                state = ModuleBuildState::Failed;
                return false;
            }
            if (!snapshot_id.empty())
                module_snapshots.emplace("-fmodule-file=gentest=" + module_source->pcm_path.string(), std::move(snapshot_id));
            external_pcm_by_identity.emplace(identity, module_source->pcm_path);

            state = ModuleBuildState::Built;
            return true;
        };

        append_module_arg_for_import = [&](std::string_view import_name, const ModuleResolutionContext &context,
                                           std::vector<std::string> &module_file_args) -> bool {
            const auto dep_it = named_module_index_by_name.find(std::string(import_name));
            if (dep_it != named_module_index_by_name.end()) {
                if (!build_named_module_pcm(dep_it->second)) {
                    return false;
                }
                module_file_args.push_back(
                    fmt::format("-fmodule-file={}={}", import_name, named_module_sources[dep_it->second].pcm_path.string()));
                return true;
            }

            const auto *external_module = resolve_external_named_module_source(import_name, context);
            if (external_module == nullptr) {
                if (external_scan_deps_hard_failure) {
                    return false;
                }
                return true;
            }
            if (!build_external_named_module_pcm(import_name, context)) {
                return false;
            }
            module_file_args.push_back(fmt::format("-fmodule-file={}={}", import_name, external_module->pcm_path.string()));
            return true;
        };

        append_transitive_module_args_for_import = [&](std::string_view import_name, const ModuleResolutionContext &context,
                                                       std::vector<std::string>        &module_file_args,
                                                       std::unordered_set<std::string> &visited) -> bool {
            const std::string import_name_str{import_name};
            if (!visited.insert(import_name_str).second) {
                return true;
            }
            if (!append_module_arg_for_import(import_name, context, module_file_args)) {
                return false;
            }

            if (const auto dep_it = named_module_index_by_name.find(import_name_str); dep_it != named_module_index_by_name.end()) {
                collect_existing_external_module_file_args(
                    normalize_compdb_lookup_path(named_module_sources[dep_it->second].source_path.string()), module_file_args);
                const auto nested_context = make_resolution_context_for_source_index(named_module_sources[dep_it->second].source_index);
                for (const auto &nested_import : named_module_sources[dep_it->second].imported_modules) {
                    if (!append_transitive_module_args_for_import(nested_import, nested_context, module_file_args, visited)) {
                        return false;
                    }
                }
                return true;
            }

            if (const auto *external_module = resolve_external_named_module_source(import_name, context); external_module != nullptr) {
                const auto &nested_context = external_module->resolution_context;
                for (const auto &nested_import : external_module->imported_modules) {
                    if (!append_transitive_module_args_for_import(nested_import, nested_context, module_file_args, visited)) {
                        return false;
                    }
                }
            } else if (external_scan_deps_hard_failure) {
                return false;
            }
            return true;
        };

        std::unordered_set<std::string> required_named_modules;
        for (const auto &imported_modules : imported_named_modules_by_source) {
            for (const auto &import_name : imported_modules) {
                if (named_module_index_by_name.contains(import_name)) {
                    required_named_modules.insert(import_name);
                }
            }
        }

        for (const auto &required_module_name : required_named_modules) {
            if (!build_named_module_pcm(named_module_index_by_name.at(required_module_name))) {
                return 1;
            }
        }

        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            const std::string source_key       = normalize_compdb_lookup_path(options.sources[idx]);
            const auto       &imported_modules = imported_named_modules_by_source[idx];

            std::vector<std::string> module_file_args;
            collect_existing_external_module_file_args(source_key, module_file_args);
            module_file_args.reserve(imported_modules.size());
            std::unordered_set<std::string> visited_module_imports;
            const auto                      root_context = make_resolution_context_for_source_index(idx);
            for (const auto &import_name : imported_modules) {
                if (!append_transitive_module_args_for_import(import_name, root_context, module_file_args, visited_module_imports)) {
                    return 1;
                }
            }
            module_file_args = normalize_module_file_args(std::move(module_file_args));
            if (!module_file_args.empty()) {
                extra_module_args_by_source[source_key] = std::move(module_file_args);
            }
        }
    }

    const auto args_adjuster = [&]() -> clang::tooling::ArgumentsAdjuster {
        const std::string compdb_dir =
            options.compilation_database ? options.compilation_database->string() : std::filesystem::current_path().string();
        // Listed-header slots whose extension the clang driver does not know
        // (.inl, .ipp, .tpp, ...) would be classified as linker input and
        // produce no compiler job. Name their language explicitly.
        std::unordered_set<std::string> header_language_sources;
        for (std::size_t idx = 0; idx < options.sources.size() && idx < options.scan_slot_kinds.size(); ++idx) {
            if (options.scan_slot_kinds[idx] == "fallback-header" && !has_driver_known_header_extension(options.sources[idx])) {
                header_language_sources.insert(normalize_compdb_lookup_path(options.sources[idx]));
            }
        }
        return [resource_dir_for_compiler, default_compiler_path, default_sysroot, extra_args, compdb_dir, explicit_host_clang_path,
                extra_module_args_by_source,
                header_language_sources](const clang::tooling::CommandLineArguments &command_line, llvm::StringRef file) {
            const auto                         extra_module_it = extra_module_args_by_source.find(normalize_compdb_lookup_path(file.str()));
            const std::span<const std::string> extra_module_args =
                extra_module_it != extra_module_args_by_source.end()
                    ? std::span<const std::string>(extra_module_it->second.data(), extra_module_it->second.size())
                    : std::span<const std::string>{};
            auto adjusted =
                build_adjusted_command_line(command_line, file, resource_dir_for_compiler, default_compiler_path, default_sysroot,
                                            extra_args, compdb_dir, extra_module_args, explicit_host_clang_path);
            if (header_language_sources.contains(normalize_compdb_lookup_path(file.str()))) {
                force_header_language(adjusted);
            }
            if (const auto log_parse = get_env_value("GENTEST_CODEGEN_LOG_PARSE_COMMANDS"); log_parse && *log_parse != "0") {
                gentest::codegen::log_err("gentest_codegen: parse command for '{}':\n", file.str());
                for (const auto &arg : adjusted) {
                    gentest::codegen::log_err("  {}\n", arg);
                }
            }
            return adjusted;
        };
    }();

    struct ParseResult : gentest::codegen::Discovery {
        int                                          status             = 0;
        bool                                         had_test_errors    = false;
        bool                                         had_fixture_errors = false;
        bool                                         had_mock_errors    = false;
        std::vector<gentest::codegen::MockClassInfo> mocks;
    };

    const bool  multi_tu            = allow_includes && options.sources.size() > 1;
    std::size_t parse_jobs          = gentest::codegen::resolve_concurrency(options.sources.size(), options.jobs);
    const auto  serial_parse_reason = forced_serial_parse_reason();
    if (parse_jobs > 1 && serial_parse_reason.has_value()) {
        parse_jobs = 1;
    }
    if (multi_tu && parse_jobs > 1) {
        prime_llvm_statistics_registry();
    }
    if (multi_tu && should_log_parse_policy()) {
        if (serial_parse_reason.has_value()) {
            gentest::codegen::log_err("gentest_codegen: forcing serial multi-TU parse ({})\n", *serial_parse_reason);
        } else {
            gentest::codegen::log_err("gentest_codegen: using multi-TU parse jobs={}\n", parse_jobs);
        }
    }
    if (multi_tu) {
        // Snapshot each TU's compile command up front so every worker gets an
        // immutable one-file view and does not need to share lookup state while
        // fanning out across separate ClangTool instances.
        std::vector<ParseResult> results(options.sources.size());
        std::vector<std::string> diag_texts(options.sources.size());

        const bool reuse       = options.incremental && options.header_declaration_registration && !options.discover_mocks &&
                                 !options.check_only && named_module_sources.empty() && !has_any_named_module_imports;
        const auto generator   = reuse ? gentest::codegen::DiscoveryCache::generator_id(argv[0]) : std::string{};
        const bool trace_cache = get_env_value("GENTEST_CODEGEN_LOG_CACHE").value_or("") == "1";

        // A digest covers one validated external gentest PCM, never another
        // provider or a transitive import. Resolve these keys before fan-out.
        using gentest::codegen::DiscoveryContext;
        std::vector<DiscoveryContext> module_inputs;
        if (!module_snapshots.empty() && !options.check_only && !mock_manifest_discovery_only) {
            module_inputs.resize(options.sources.size());
            for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
                const auto &imports = imported_named_modules_by_source[idx];
                if (tool_compile_commands[idx].size() != 1 || imports.size() != 1 || imports.front() != "gentest")
                    continue;
                const auto args = extra_module_args_by_source.find(normalize_compdb_lookup_path(options.sources[idx]));
                if (args == extra_module_args_by_source.end() || args->second.size() != 1)
                    continue;
                const auto snapshot = module_snapshots.find(args->second.front());
                if (snapshot != module_snapshots.end())
                    module_inputs[idx] = {.fingerprint = snapshot->second, .module_arg = snapshot->first};
            }
        }

        const auto parse_one = [&](std::size_t idx) {
            if (const auto delay = get_env_value("GENTEST_CODEGEN_TEST_DELAY_SLOT"); delay.has_value()) {
                const std::size_t separator = delay->find(':');
                std::size_t       delayed_slot{};
                unsigned          delay_ms{};
                if (separator != std::string::npos) {
                    const std::string_view slot_text{delay->data(), separator};
                    const std::string_view delay_text{delay->data() + separator + 1, delay->size() - separator - 1};
                    const auto [slot_end, slot_error] =
                        std::from_chars(slot_text.data(), slot_text.data() + slot_text.size(), delayed_slot);
                    const auto [delay_end, delay_error] =
                        std::from_chars(delay_text.data(), delay_text.data() + delay_text.size(), delay_ms);
                    if (slot_error == std::errc{} && slot_end == slot_text.data() + slot_text.size() && delay_error == std::errc{} &&
                        delay_end == delay_text.data() + delay_text.size() && delayed_slot == idx && delay_ms <= 5000) {
                        std::this_thread::sleep_for(std::chrono::milliseconds{delay_ms});
                    }
                }
            }
            if (const auto wrapped_source = resolve_wrapped_source_from_codegen_shim(options.sources[idx]); wrapped_source.has_value()) {
                clang::tooling::CommandLineArguments wrapped_command_line;
                if (!compile_commands[idx].empty()) {
                    wrapped_command_line = build_augmented_scan_command_line(compile_commands[idx], direct_compile_commands[idx],
                                                                             options.sources[idx], wrapped_source->string());
                }
                if (wrapped_source->filename() == "main.cpp" && !source_contains_codegen_markers(*wrapped_source) &&
                    !source_has_active_include_directives(
                        *wrapped_source, std::span<const std::string>(wrapped_command_line.data(), wrapped_command_line.size()),
                        scan_include_search_paths[idx])) {
                    results[idx] = ParseResult{};
                    diag_texts[idx].clear();
                    return;
                }
            }

#if CLANG_VERSION_MAJOR < 21
            llvm::IntrusiveRefCntPtr<clang::DiagnosticOptions> tu_diag_options;
#else
            clang::DiagnosticOptions tu_diag_options;
#endif
            std::string                                diag_buffer;
            llvm::raw_string_ostream                   diag_stream(diag_buffer);
            std::unique_ptr<clang::DiagnosticConsumer> tu_diag_consumer;
#if CLANG_VERSION_MAJOR >= 21
            tu_diag_consumer = std::make_unique<clang::TextDiagnosticPrinter>(diag_stream, tu_diag_options, /*OwnsOutputStream=*/false);
#else
            tu_diag_options  = new clang::DiagnosticOptions();
            tu_diag_consumer = std::make_unique<clang::TextDiagnosticPrinter>(diag_stream, tu_diag_options.get(),
                                                                              /*OwnsOutputStream=*/false);
#endif
            if (options.quiet_clang) {
                tu_diag_consumer = std::make_unique<ErrorOnlyDiagnosticConsumer>(std::move(tu_diag_consumer));
            }

            std::unordered_map<std::string, std::vector<clang::tooling::CompileCommand>> file_commands;
            file_commands.emplace(normalize_compdb_lookup_path(options.sources[idx]), tool_compile_commands[idx]);
            const SnapshotCompilationDatabase file_database{std::move(file_commands)};

            // Use a per-tool physical filesystem instance. llvm::vfs::getRealFileSystem()
            // shares process working directory state and is documented as thread-hostile.
            auto                                            physical_fs_unique = llvm::vfs::createPhysicalFileSystem();
            llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem> base_fs;
            if (physical_fs_unique) {
                base_fs = llvm::IntrusiveRefCntPtr<llvm::vfs::FileSystem>(physical_fs_unique.release());
            } else {
                base_fs = llvm::vfs::getRealFileSystem();
            }

            clang::tooling::ClangTool tool{
                file_database,
                std::vector<std::string>{options.sources[idx]},
                std::make_shared<clang::PCHContainerOperations>(),
                base_fs,
            };
            bool       mapped_source = false;
            const auto overlay_include_paths =
                scan_include_search_paths_from_compile_commands(tool_compile_commands[idx], options.sources[idx]);
            if (named_module_sources.empty() && !has_any_named_module_imports) {
                const auto normalized_overlay = build_normalized_module_source_overlay(
                    options.sources[idx], overlay_include_paths,
                    std::span<const std::string>(scan_command_lines[idx].data(), scan_command_lines[idx].size()));
                if (normalized_overlay.has_value()) {
                    mapped_source = true;
                    tool.mapVirtualFile(options.sources[idx], *normalized_overlay);
                }
            }
            tool.appendArgumentsAdjuster(args_adjuster);
            tool.appendArgumentsAdjuster(syntax_only_adjuster);

            std::optional<gentest::codegen::DiscoveryCache> cache;
            // Older Clang versions can omit an explicit -fmodules when reconstructing cc1 arguments.
            const auto &command = scan_command_lines[idx];
            if (!mapped_source && std::ranges::find(command, "-fmodules") == command.end()) {
                if (!generator.empty()) {
                    cache.emplace(options, generator, idx, DiscoveryContext{.fingerprint = compile_context_fingerprints[idx]});
                } else if (!module_inputs.empty() && !module_inputs[idx].module_arg.empty()) {
                    cache.emplace(options, module_generator, idx, module_inputs[idx]);
                }
            }
            if (cache) {
                const bool hit = cache->load(tool, results[idx]);
                if (trace_cache)
                    gentest::codegen::log_err("gentest_codegen: discovery {} for '{}'\n", hit ? "hit" : "miss", options.sources[idx]);
                if (hit)
                    return;
            }
            tool.setDiagnosticConsumer(tu_diag_consumer.get());
            const auto prior_diagnostics = gentest::codegen::diagnostic_count;

            std::vector<TestCaseInfo> local_cases;
            TestCaseCollector collector{local_cases, options.strict_fixture, allow_includes, options.header_declaration_registration,
                                        options.module_importer_registration};
            std::vector<FixtureDeclInfo>                 local_fixtures;
            FixtureDeclCollector                         fixture_collector{local_fixtures, options.header_declaration_registration,
                                                                           options.module_importer_registration};
            std::vector<gentest::codegen::MockClassInfo> local_mocks;
            std::optional<MockUsageCollector>            mock_collector;
            if (options.discover_mocks) {
                mock_collector.emplace(local_mocks);
            }
            std::vector<std::string> local_dependencies;

            MatchFinder finder;
            register_codegen_matchers(finder, collector, fixture_collector, mock_collector.has_value() ? &*mock_collector : nullptr,
                                      !mock_manifest_discovery_only);
            MatchFinderActionFactory action_factory{finder,
                                                    local_dependencies,
                                                    allow_includes,
                                                    options.discover_mocks,
                                                    idx < options.scan_slot_kinds.size() &&
                                                        options.scan_slot_kinds[idx] == "fallback-header",
                                                    mock_collector.has_value() ? &*mock_collector : nullptr,
                                                    cache ? &*cache : nullptr};

            ParseResult result;
            result.status             = tool.run(&action_factory);
            result.had_test_errors    = !mock_manifest_discovery_only && collector.has_errors();
            result.had_fixture_errors = !mock_manifest_discovery_only && fixture_collector.has_errors();
            result.had_mock_errors    = mock_collector.has_value() && mock_collector->has_errors();
            for (auto &test : local_cases) {
                test.scan_slot    = idx;
                test.scan_context = idx < options.compile_context_ids.size() ? options.compile_context_ids[idx] : options.sources[idx];
            }
            for (auto &fixture : local_fixtures) {
                fixture.scan_slot    = idx;
                fixture.scan_context = idx < options.compile_context_ids.size() ? options.compile_context_ids[idx] : options.sources[idx];
            }
            result.cases        = std::move(local_cases);
            result.fixtures     = std::move(local_fixtures);
            result.mocks        = std::move(local_mocks);
            result.dependencies = std::move(local_dependencies);
            diag_stream.flush();
            // Discovery snapshots do not serialize mock definitions or diagnostics.
            if (cache && result.status == 0 && !result.had_test_errors && !result.had_fixture_errors && !result.had_mock_errors &&
                result.mocks.empty() && diag_buffer.empty() && prior_diagnostics == gentest::codegen::diagnostic_count)
                cache->store(result);
            results[idx]    = std::move(result);
            diag_texts[idx] = std::move(diag_buffer);
        };

        std::vector<std::size_t> authored_slots;
        std::vector<std::size_t> fallback_slots;
        for (std::size_t idx = 0; idx < options.sources.size(); ++idx) {
            const bool fallback = idx < options.scan_slot_kinds.size() && options.scan_slot_kinds[idx] == "fallback-header";
            (fallback ? fallback_slots : authored_slots).push_back(idx);
        }

        bool       llvm_warmed = false;
        const auto parse_wave  = [&](const std::vector<std::size_t> &indices) {
            if (indices.empty()) {
                return;
            }
            std::size_t parallel_start = 0;
            // Run one input serially to initialize Clang/LLVM lazy globals
            // before the first parallel wave. Every subsequent worker still
            // writes only its own pre-indexed ParseResult.
            if (parse_jobs > 1 && !llvm_warmed) {
                parse_one(indices.front());
                llvm_warmed    = true;
                parallel_start = 1;
            }
            // The serial warm-up and fallback selection can leave a single input.
            const auto remaining = indices.size() - parallel_start;
            if (should_log_parse_policy()) {
                gentest::codegen::log_err("gentest_codegen: parse wave workers={}\n", std::min(remaining, parse_jobs));
            }
            if (parse_jobs > 1) {
                gentest::codegen::parallel_for(remaining, parse_jobs,
                                               [&](std::size_t local_idx) { parse_one(indices[parallel_start + local_idx]); });
            } else {
                for (const std::size_t idx : indices) {
                    parse_one(idx);
                }
            }
        };

        parse_wave(authored_slots);

        // Explicitly listed headers are fallback slots. Scan them only when no
        // real authored-TU slot reached the physical header in its dependency
        // graph; skipped slots intentionally retain an empty indexed result.
        std::unordered_set<std::string> authored_reachability;
        for (const std::size_t idx : authored_slots) {
            for (const auto &dependency : results[idx].dependencies) {
                authored_reachability.insert(normalize_compdb_lookup_path(dependency));
            }
        }
        std::vector<std::size_t> active_fallback_slots;
        for (const std::size_t idx : fallback_slots) {
            if (!authored_reachability.contains(normalize_compdb_lookup_path(options.sources[idx]))) {
                active_fallback_slots.push_back(idx);
            }
        }
        parse_wave(active_fallback_slots);

        int  status     = 0;
        bool had_errors = false;
        for (const auto &text : diag_texts) {
            if (!text.empty()) {
                gentest::codegen::log_err_raw(text);
            }
        }
        for (auto &r : results) {
            if (status == 0 && r.status != 0) {
                status = r.status;
            }
            had_errors = had_errors || r.had_test_errors || r.had_fixture_errors || r.had_mock_errors;
            cases.insert(cases.end(), std::make_move_iterator(r.cases.begin()), std::make_move_iterator(r.cases.end()));
            fixtures.insert(fixtures.end(), std::make_move_iterator(r.fixtures.begin()), std::make_move_iterator(r.fixtures.end()));
            mocks.insert(mocks.end(), std::make_move_iterator(r.mocks.begin()), std::make_move_iterator(r.mocks.end()));
            depfile_dependencies.insert(depfile_dependencies.end(), std::make_move_iterator(r.dependencies.begin()),
                                        std::make_move_iterator(r.dependencies.end()));
        }
        if (status != 0) {
            return status;
        }
        if (had_errors) {
            return 1;
        }
    } else {
        std::unordered_map<std::string, std::vector<clang::tooling::CompileCommand>> file_commands;
        for (std::size_t i = 0; i < options.sources.size(); ++i) {
            file_commands.emplace(normalize_compdb_lookup_path(options.sources[i]), tool_compile_commands[i]);
        }
        const SnapshotCompilationDatabase file_database{std::move(file_commands)};
        clang::tooling::ClangTool         tool{file_database, options.sources};
        std::vector<std::string>          normalized_overlays;
        normalized_overlays.reserve(options.sources.size());
        for (std::size_t i = 0; i < options.sources.size(); ++i) {
            const auto overlay_include_paths =
                scan_include_search_paths_from_compile_commands(tool_compile_commands[i], options.sources[i]);
            if (named_module_sources.empty() && !has_any_named_module_imports) {
                if (auto normalized_overlay = build_normalized_module_source_overlay(
                        options.sources[i], overlay_include_paths,
                        std::span<const std::string>(scan_command_lines[i].data(), scan_command_lines[i].size()));
                    normalized_overlay.has_value()) {
                    normalized_overlays.push_back(std::move(*normalized_overlay));
                    tool.mapVirtualFile(options.sources[i], normalized_overlays.back());
                }
            }
        }
        tool.setDiagnosticConsumer(diag_consumer.get());
        tool.appendArgumentsAdjuster(args_adjuster);
        tool.appendArgumentsAdjuster(syntax_only_adjuster);

        TestCaseCollector    collector{cases, options.strict_fixture, allow_includes, options.header_declaration_registration,
                                       options.module_importer_registration};
        FixtureDeclCollector fixture_collector{fixtures, options.header_declaration_registration, options.module_importer_registration};
        std::optional<MockUsageCollector> mock_collector;
        if (options.discover_mocks) {
            mock_collector.emplace(mocks);
        }
        std::vector<std::string> depfile_dependencies_local;

        MatchFinder finder;
        register_codegen_matchers(finder, collector, fixture_collector, mock_collector.has_value() ? &*mock_collector : nullptr,
                                  !mock_manifest_discovery_only);
        MatchFinderActionFactory action_factory{finder,
                                                depfile_dependencies_local,
                                                allow_includes,
                                                options.discover_mocks,
                                                !options.scan_slot_kinds.empty() && options.scan_slot_kinds.front() == "fallback-header",
                                                mock_collector.has_value() ? &*mock_collector : nullptr};

        const int status = tool.run(&action_factory);
        if (status != 0) {
            return status;
        }
        if ((!mock_manifest_discovery_only && (collector.has_errors() || fixture_collector.has_errors())) ||
            (mock_collector.has_value() && mock_collector->has_errors())) {
            return 1;
        }
        for (auto &test : cases) {
            test.scan_slot    = 0;
            test.scan_context = !options.compile_context_ids.empty() ? options.compile_context_ids.front() : options.sources.front();
        }
        for (auto &fixture : fixtures) {
            fixture.scan_slot    = 0;
            fixture.scan_context = !options.compile_context_ids.empty() ? options.compile_context_ids.front() : options.sources.front();
        }
        depfile_dependencies.insert(depfile_dependencies.end(), std::make_move_iterator(depfile_dependencies_local.begin()),
                                    std::make_move_iterator(depfile_dependencies_local.end()));
    }

    merge_duplicate_mocks(mocks);

    if (options.header_declaration_registration) {
        if (!merge_header_declaration_occurrences(cases, fixtures)) {
            return 1;
        }
    }

    if (!mock_manifest_discovery_only && allow_includes) {
        if (!enforce_unique_base_names(cases)) {
            return 1;
        }
    }

    if (!mock_manifest_discovery_only && !options.header_declaration_registration && !resolve_free_fixtures(cases, fixtures)) {
        return 1;
    }

    std::ranges::sort(cases, {}, &TestCaseInfo::display_name);

    if (!options.check_only && options.tu_output_dir.empty() && options.mock_manifest_output_path.empty()) {
        gentest::codegen::log_err_raw("gentest_codegen: --output-dir is required unless --check is specified\n");
        return 1;
    }

    if (options.compilation_database) {
        depfile_dependencies.push_back((options.compilation_database->lexically_normal() / "compile_commands.json").generic_string());
    }

    auto final_options                             = options;
    final_options.module_interface_sources         = std::move(module_interface_sources);
    final_options.module_interface_names_by_source = std::move(module_interface_names_by_source);
    final_options.compile_context_fingerprints     = std::move(compile_context_fingerprints);
    std::string module_wrapper_error;
    if (!validate_module_wrapper_outputs(final_options, module_wrapper_error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", module_wrapper_error);
        return 1;
    }
    std::string module_registration_error;
    if (!validate_module_registration_outputs(final_options, module_registration_error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", module_registration_error);
        return 1;
    }
    std::string mock_domain_error;
    if (!gentest::codegen::validate_mock_output_domains(final_options, mock_domain_error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", mock_domain_error);
        return 1;
    }
    std::string generated_artifact_error;
    if (!gentest::codegen::validate_generated_artifact_outputs(final_options, generated_artifact_error)) {
        gentest::codegen::log_err("gentest_codegen: {}\n", generated_artifact_error);
        return 1;
    }
    if (!options.mock_registration_manifest_path.empty()) {
        auto manifest = gentest::codegen::mock_manifest::read(options.mock_registration_manifest_path);
        if (!manifest.error.empty()) {
            gentest::codegen::log_err("gentest_codegen: {}\n", manifest.error);
            return 1;
        }

        std::string manifest_domain_error;
        if (!validate_manifest_mock_domain_modules(manifest.mocks, manifest.mock_output_domain_modules, manifest_domain_error)) {
            gentest::codegen::log_err("gentest_codegen: {}\n", manifest_domain_error);
            return 1;
        }

        std::map<std::string, std::size_t> registration_module_counts;
        for (const auto &source : final_options.sources) {
            const auto module_it = final_options.module_interface_names_by_source.find(source);
            if (module_it != final_options.module_interface_names_by_source.end() && !module_it->second.empty()) {
                ++registration_module_counts[module_it->second];
            }
        }

        for (const auto &mock : manifest.mocks) {
            if (mock.definition_kind == gentest::codegen::MockClassInfo::DefinitionKind::HeaderLike) {
                gentest::codegen::log_err(
                    "gentest_codegen: --mock-registration-manifest does not support header-like mock '{}' in module registration mode\n",
                    mock.qualified_name);
                return 1;
            }
            const auto module_count_it = registration_module_counts.find(mock.definition_module_name);
            if (module_count_it == registration_module_counts.end()) {
                gentest::codegen::log_err(
                    "gentest_codegen: mock registration manifest references module '{}' but no module registration input provides it\n",
                    mock.definition_module_name);
                return 1;
            }
            if (module_count_it->second > 1) {
                gentest::codegen::log_err(
                    "gentest_codegen: multiple module registration inputs provide module '{}' for mock registration manifest\n",
                    mock.definition_module_name);
                return 1;
            }
        }
        depfile_dependencies.push_back(options.mock_registration_manifest_path.generic_string());

        std::vector<gentest::codegen::MockClassInfo> registration_mocks;
        registration_mocks.reserve(manifest.mocks.size());
        for (auto &mock : manifest.mocks) {
            if (mock.definition_kind == gentest::codegen::MockClassInfo::DefinitionKind::NamedModule) {
                registration_mocks.push_back(std::move(mock));
            }
        }
        merge_duplicate_mocks(registration_mocks);
        mocks = std::move(registration_mocks);
    }
    if (!options.module_registration_outputs.empty() && !mocks.empty()) {
        if (mocks.front().definition_kind == gentest::codegen::MockClassInfo::DefinitionKind::HeaderLike) {
            gentest::codegen::log_err(
                "gentest_codegen: MODULE_REGISTRATION cannot generate direct mocks for header-defined type '{}'; use gentest_add_mocks "
                "with a separate mock target\n",
                mocks.front().qualified_name);
            return 1;
        }
        gentest::codegen::log_err(
            "gentest_codegen: MODULE_REGISTRATION cannot generate direct mocks owned by named module '{}'; export a mock-provider API "
            "from the module and attach its generated implementation explicitly\n",
            mocks.front().definition_module_name);
        return 1;
    }
    if (options.check_only) {
        return 0;
    }
    const auto mock_output_domain_modules = mock_domain_modules_from_context(final_options);
    if (!options.mock_manifest_output_path.empty()) {
        std::string manifest_error;
        if (!gentest::codegen::mock_manifest::write(options.mock_manifest_output_path, mocks, mock_output_domain_modules, manifest_error)) {
            gentest::codegen::log_err("gentest_codegen: {}\n", manifest_error);
            return 1;
        }
        if (mock_manifest_discovery_only) {
            if (!write_depfile(final_options, depfile_dependencies)) {
                return 1;
            }
            return 0;
        }
    }
    if (!final_options.mock_aggregate_module_path.empty() && !has_named_module_mock(mocks)) {
        gentest::codegen::log_err("gentest_codegen: mock aggregate module '{}' has no named-module mocks to re-export\n",
                                  final_options.mock_aggregate_module_name);
        return 1;
    }
    if (!write_mock_aggregate_module(final_options, mock_output_domain_modules)) {
        return 1;
    }
    gentest::codegen::RegistrationInventory inventory;
    const int                               emit_status = gentest::codegen::emit(final_options, cases, fixtures, mocks, &inventory);
    if (emit_status != 0) {
        return emit_status;
    }
    if (!write_depfile(final_options, depfile_dependencies)) {
        return 1;
    }
    return gentest::codegen::write_artifact_manifest(final_options, inventory) ? 0 : 1;
}
