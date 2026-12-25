// Implementation of template-based emission for test cases

#include "emit.hpp"

#include "artifact_manifest.hpp"
#include "log.hpp"
#include "parallel_for.hpp"
#include "render.hpp"
#include "render_mocks.hpp"
#include "scan_utils.hpp"
#include "templates.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <llvm/ADT/StringExtras.h>
#include <llvm/ADT/StringRef.h>
#include <llvm/Support/JSON.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/SHA256.h>
#include <llvm/Support/raw_ostream.h>
#include <map>
#include <ranges>
#include <set>
#include <span>
#include <string>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(_WIN32)
#include <process.h>
#else
#include <unistd.h>
#endif

namespace gentest::codegen {

namespace {
using gentest::codegen::scan::is_any_import_scan_line;
using gentest::codegen::scan::is_global_module_fragment_scan_line;
using gentest::codegen::scan::is_preprocessor_directive_scan_line;
using gentest::codegen::scan::looks_like_import_scan_prefix;
using gentest::codegen::scan::looks_like_named_module_scan_prefix;
using gentest::codegen::scan::normalize_scan_module_preamble_source;
using gentest::codegen::scan::parse_imported_module_name_from_scan_line;
using gentest::codegen::scan::parse_include_header_from_scan_line;
using gentest::codegen::scan::parse_named_module_name_from_scan_line;
using gentest::codegen::scan::process_scan_physical_line;
using gentest::codegen::scan::ScanStreamState;
using gentest::codegen::scan::skip_utf8_bom;
using gentest::codegen::scan::split_scan_statements;
using gentest::codegen::scan::strip_comments_for_line_scan;
using gentest::codegen::scan::trim_ascii_copy;

namespace fs = std::filesystem;

bool ensure_dir(const fs::path &dir) {
    std::error_code ec;
    fs::create_directories(dir, ec);
    if (ec) {
        log_err("gentest_codegen: failed to create directory '{}': {}\n", dir.string(), ec.message());
        return false;
    }
    return true;
}

std::string normalize_path_key(const fs::path &path) {
    std::error_code ec;
    fs::path        abs = fs::absolute(path, ec);
    if (ec) {
        abs = path;
        ec.clear();
    }
    fs::path canon = fs::weakly_canonical(abs, ec);
    if (!ec)
        abs = std::move(canon);
    abs             = abs.lexically_normal();
    std::string key = abs.generic_string();
#if defined(_WIN32)
    for (auto &ch : key)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
#endif
    return key;
}

std::string casefolded_path_key(const fs::path &path) {
    std::string key = normalize_path_key(path);
    for (auto &ch : key)
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    return key;
}

bool path_is_under(const fs::path &path, const fs::path &root) {
    auto pit = path.begin();
    auto rit = root.begin();
    for (; rit != root.end(); ++rit, ++pit) {
        if (pit == path.end() || *pit != *rit) {
            return false;
        }
    }
    return true;
}

// Keep original include spellings. Only diagnostic locations are relative to the source root.
class RenderPaths {
  public:
    explicit RenderPaths(const CollectorOptions &opts) {
        if (opts.source_root && !opts.source_root->empty())
            root = normalize_path_key(*opts.source_root);
    }

    const std::string &key(const std::string &filename) {
        auto [it, inserted] = keys.try_emplace(filename);
        if (inserted)
            it->second = normalize_path_key(fs::path(filename));
        return it->second;
    }

    void relativize(std::string &filename) {
        if (root.empty())
            return;
        auto [it, inserted] = locations.try_emplace(filename);
        if (inserted) {
            const fs::path file(key(filename));
            const auto     relative = path_is_under(file, root) ? file.lexically_relative(root) : fs::path{};
            it->second              = relative.empty() ? fs::path(filename).generic_string() : relative.generic_string();
        }
        filename = it->second;
    }

  private:
    fs::path                                     root;
    std::unordered_map<std::string, std::string> keys;
    std::unordered_map<std::string, std::string> locations;
};

std::optional<std::uint32_t> parse_tu_index(std::string_view filename) {
    // Only accept generated TU wrapper names that start with "tu_".
    // Parsing interior "tu_####" fragments from arbitrary basenames can
    // produce duplicate register symbol names for different source files.
    if (!filename.starts_with("tu_")) {
        return std::nullopt;
    }
    std::size_t   i      = 3;
    std::uint32_t value  = 0;
    std::size_t   digits = 0;
    while (i < filename.size()) {
        const char ch = filename[i];
        if (ch < '0' || ch > '9') {
            break;
        }
        value = value * 10u + static_cast<std::uint32_t>(ch - '0');
        ++digits;
        ++i;
    }
    if (digits == 0) {
        return std::nullopt;
    }
    return value;
}

fs::path resolve_tu_header_output(const CollectorOptions &opts, std::size_t idx) {
    if (idx < opts.tu_output_headers.size() && !opts.tu_output_headers[idx].empty()) {
        return opts.tu_output_headers[idx];
    }

    fs::path header_out = opts.tu_output_dir / fs::path(opts.sources[idx]).filename();
    header_out.replace_extension(".h");
    return header_out;
}

// The run classified each source once, with its own compile command (macros and include
// paths); re-reading the file here without them could disagree with that answer.
bool is_module_interface_source(const CollectorOptions &opts, const fs::path &path) {
    return opts.module_interface_sources.contains(path.string());
}

fs::path resolve_module_wrapper_output(const CollectorOptions &opts, std::size_t idx) { return opts.module_wrapper_outputs[idx]; }

fs::path resolve_module_registration_output(const CollectorOptions &opts, std::size_t idx) { return opts.module_registration_outputs[idx]; }

fs::path resolve_header_registration_output(const CollectorOptions &opts, std::size_t idx) { return opts.header_registration_outputs[idx]; }

std::string compile_context_id_for(const CollectorOptions &opts, std::size_t idx) {
    if (idx < opts.compile_context_ids.size() && !opts.compile_context_ids[idx].empty()) {
        return opts.compile_context_ids[idx];
    }
    return idx < opts.sources.size() ? opts.sources[idx] : std::string{};
}

bool read_file(const fs::path &path, std::string &out);

struct SourceMockCodegenIncludes {
    struct Range {
        std::size_t begin = 0;
        std::size_t end   = 0;
    };

    bool               has_mock_codegen     = false;
    bool               has_registry_codegen = false;
    bool               has_impl_codegen     = false;
    bool               has_mock_api_header  = false;
    std::vector<Range> manual_codegen_include_ranges;

    [[nodiscard]] bool has_complete_manual_codegen() const { return has_mock_codegen || (has_registry_codegen && has_impl_codegen); }
    [[nodiscard]] bool has_any_manual_codegen() const { return has_mock_codegen || has_registry_codegen || has_impl_codegen; }
};

struct PerSourceEmitData {
    std::set<fs::path>                 headers;
    std::vector<TestCaseInfo>          cases;
    std::vector<FixtureDeclInfo>       fixtures;
    std::vector<const MockClassInfo *> direct_module_mocks;
    bool                               needs_mock_codegen_include = false;
};

bool is_mock_codegen_header_name(std::string_view header) {
    return header == "gentest/mock_codegen.h" || header == "gentest/mock_registry_codegen.h" || header == "gentest/mock_impl_codegen.h";
}

SourceMockCodegenIncludes scan_source_mock_codegen_includes(std::string_view text) {
    SourceMockCodegenIncludes includes;
    std::size_t               cursor = 0;
    ScanStreamState           scan_state;
    scan_state.warn_on_unknown_conditions = false;

    while (cursor < text.size()) {
        const std::size_t line_end = text.find('\n', cursor);
        const std::size_t next     = line_end == std::string_view::npos ? text.size() : line_end + 1;
        std::string_view  line     = text.substr(cursor, next - cursor);
        if (!line.empty() && line.back() == '\n') {
            line.remove_suffix(1);
        }
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }

        const bool branch_active_before = scan_state.current_branch_active;
        const auto processed            = process_scan_physical_line(line, scan_state);

        auto record_header = [&](const std::optional<std::string> &header) {
            if (!header.has_value()) {
                return;
            }
            includes.has_mock_codegen     = includes.has_mock_codegen || *header == "gentest/mock_codegen.h";
            includes.has_registry_codegen = includes.has_registry_codegen || *header == "gentest/mock_registry_codegen.h";
            includes.has_impl_codegen     = includes.has_impl_codegen || *header == "gentest/mock_impl_codegen.h";
            includes.has_mock_api_header  = includes.has_mock_api_header || *header == "gentest/mock.h";
            if (is_mock_codegen_header_name(*header)) {
                includes.manual_codegen_include_ranges.push_back(SourceMockCodegenIncludes::Range{
                    .begin = cursor,
                    .end   = next,
                });
            }
        };

        if (processed.is_active_code) {
            record_header(parse_include_header_from_scan_line(processed.stripped));
        } else if (processed.is_preprocessor && branch_active_before) {
            record_header(parse_include_header_from_scan_line(line));
        }
        cursor = next;
    }

    return includes;
}

struct ModuleGlobalFragmentInsertLocation {
    std::size_t offset                     = 0;
    bool        synthesize_global_fragment = false;
};

std::optional<ModuleGlobalFragmentInsertLocation> find_module_global_fragment_insert_location(std::string_view text) {
    bool            seen_global_fragment  = false;
    std::size_t     cursor                = 0;
    std::size_t     global_fragment_after = 0;
    std::string     pending_module;
    ScanStreamState scan_state;
    scan_state.warn_on_unknown_conditions = false;

    while (cursor < text.size()) {
        const std::size_t line_end = text.find('\n', cursor);
        const std::size_t next     = line_end == std::string_view::npos ? text.size() : line_end + 1;
        std::string_view  line     = text.substr(cursor, next - cursor);
        if (!line.empty() && line.back() == '\n') {
            line.remove_suffix(1);
        }
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const auto processed = process_scan_physical_line(line, scan_state);
        if (!processed.is_active_code) {
            cursor = next;
            continue;
        }

        for (const auto &statement : split_scan_statements(processed.stripped)) {
            if (statement.empty()) {
                continue;
            }

            if (is_global_module_fragment_scan_line(statement)) {
                seen_global_fragment  = true;
                global_fragment_after = next;
                pending_module.clear();
                continue;
            }

            if (pending_module.empty()) {
                if (!looks_like_named_module_scan_prefix(statement)) {
                    continue;
                }
                pending_module = statement;
            } else {
                pending_module.push_back(' ');
                pending_module.append(statement);
            }

            if (statement.find(';') == std::string::npos) {
                continue;
            }

            if (parse_named_module_name_from_scan_line(pending_module).has_value()) {
                if (seen_global_fragment) {
                    return ModuleGlobalFragmentInsertLocation{
                        .offset                     = global_fragment_after,
                        .synthesize_global_fragment = false,
                    };
                }
                // Nothing may precede a byte order mark.
                return ModuleGlobalFragmentInsertLocation{
                    .offset                     = text.size() - skip_utf8_bom(text).size(),
                    .synthesize_global_fragment = true,
                };
            }
            pending_module.clear();
        }
        cursor = next;
    }

    return std::nullopt;
}

std::optional<std::size_t> find_module_purview_import_insert_offset(std::string_view text) {
    std::size_t     cursor = 0;
    std::string     pending_module;
    ScanStreamState scan_state;
    scan_state.warn_on_unknown_conditions = false;

    while (cursor < text.size()) {
        const std::size_t line_end = text.find('\n', cursor);
        const std::size_t next     = line_end == std::string_view::npos ? text.size() : line_end + 1;
        std::string_view  line     = text.substr(cursor, next - cursor);
        if (!line.empty() && line.back() == '\n') {
            line.remove_suffix(1);
        }
        if (!line.empty() && line.back() == '\r') {
            line.remove_suffix(1);
        }
        const auto processed = process_scan_physical_line(line, scan_state);
        if (!processed.is_active_code) {
            cursor = next;
            continue;
        }

        for (const auto &statement : split_scan_statements(processed.stripped)) {
            if (statement.empty()) {
                continue;
            }

            if (is_global_module_fragment_scan_line(statement)) {
                pending_module.clear();
                continue;
            }

            if (pending_module.empty()) {
                if (!looks_like_named_module_scan_prefix(statement)) {
                    continue;
                }
                pending_module = statement;
            } else {
                pending_module.push_back(' ');
                pending_module.append(statement);
            }

            if (statement.find(';') == std::string::npos) {
                continue;
            }

            if (parse_named_module_name_from_scan_line(pending_module).has_value()) {
                return next;
            }
            pending_module.clear();
        }
        cursor = next;
    }

    return std::nullopt;
}

void append_original_segment_skipping_ranges(std::string &rendered, std::string_view original, std::size_t &cursor, std::size_t target,
                                             const std::vector<SourceMockCodegenIncludes::Range> &skipped_ranges,
                                             std::size_t                                         &skipped_idx) {
    while (cursor < target) {
        while (skipped_idx < skipped_ranges.size() && skipped_ranges[skipped_idx].end <= cursor) {
            ++skipped_idx;
        }
        if (skipped_idx < skipped_ranges.size() && skipped_ranges[skipped_idx].begin <= cursor) {
            cursor = std::min(target, skipped_ranges[skipped_idx].end);
            if (cursor >= skipped_ranges[skipped_idx].end) {
                ++skipped_idx;
            }
            continue;
        }

        std::size_t next = target;
        if (skipped_idx < skipped_ranges.size()) {
            next = std::min(next, skipped_ranges[skipped_idx].begin);
        }
        if (next > cursor) {
            rendered.append(original.data() + cursor, next - cursor);
            cursor = next;
        }
    }
}

std::string render_module_mock_api_import_block() {
    std::string out;
    out.reserve(80);
    out.append("\n// gentest_codegen: injected mock API import.\n");
    out.append("import gentest.mock;\n");
    return out;
}

std::string render_module_mock_api_include_block() {
    std::string out;
    out.reserve(192);
    out.append("\n// gentest_codegen: injected mock API include.\n");
    out.append("#define GENTEST_NO_AUTO_MOCK_INCLUDE 1\n");
    out.append("#include \"gentest/mock.h\"\n");
    out.append("#undef GENTEST_NO_AUTO_MOCK_INCLUDE\n");
    return out;
}

std::string render_module_mock_codegen_include_block() {
    std::string out;
    out.reserve(192);
    out.append("\n// gentest_codegen: injected mock codegen include.\n");
    out.append("#if defined(__clang__)\n");
    out.append("#pragma clang diagnostic push\n");
    out.append("#pragma clang diagnostic ignored \"-Winclude-angled-in-module-purview\"\n");
    out.append("#endif\n");
    out.append("#include \"gentest/mock_codegen.h\"\n");
    out.append("#if defined(__clang__)\n");
    out.append("#pragma clang diagnostic pop\n");
    out.append("#endif\n");
    return out;
}

enum class RegistrationSource { Header, ModuleImporter, ModuleWrapper };
enum class RegistrationSupport { Basic, LocalFixtures, Full };

// The importer and the standalone header must provide the same wrapper dependencies.
std::string registration_preamble(RegistrationSupport support) {
    if (support == RegistrationSupport::Full) {
        return std::string(tpl::registration_preamble_full);
    }
    std::string preamble(tpl::registration_preamble_light);
    if (support == RegistrationSupport::LocalFixtures) {
        preamble += tpl::local_fixture_includes;
    }
    return preamble;
}

std::string render_module_registration_support_include_block(RegistrationSupport support) {
    return "\n// gentest_codegen: injected registration support includes.\n" + registration_preamble(support);
}

std::string render_module_registration_include_block(std::string_view registration_header_name) {
    std::string out;
    out.reserve(registration_header_name.size() + 192);
    out.append("\n// gentest_codegen: injected TU registration include.\n");
    out.append("#if !defined(GENTEST_CODEGEN) && __has_include(\"");
    out.append(registration_header_name);
    out.append("\")\n");
    out.append("#define GENTEST_TU_REGISTRATION_HEADER_NO_PREAMBLE 1\n");
    out.append("#include \"");
    out.append(registration_header_name);
    out.append("\"\n");
    out.append("#undef GENTEST_TU_REGISTRATION_HEADER_NO_PREAMBLE\n");
    out.append("#endif\n");
    return out;
}

bool namespace_chains_equal(const std::vector<MockNamespaceScopeInfo> &lhs, const std::vector<MockNamespaceScopeInfo> &rhs) {
    if (lhs.size() != rhs.size()) {
        return false;
    }
    for (std::size_t i = 0; i < lhs.size(); ++i) {
        if (lhs[i].name != rhs[i].name || lhs[i].is_inline != rhs[i].is_inline || lhs[i].is_exported != rhs[i].is_exported ||
            lhs[i].lexical_close_group != rhs[i].lexical_close_group || lhs[i].reopen_prefix != rhs[i].reopen_prefix) {
            return false;
        }
    }
    return true;
}

std::string render_namespace_scope_close(const std::vector<MockNamespaceScopeInfo> &chain) {
    std::string out;
    out.reserve(chain.size() * 32);
    std::size_t last_group = 0;
    bool        have_group = false;
    for (const auto &it : std::ranges::reverse_view(chain)) {
        if (have_group && it.lexical_close_group == last_group) {
            continue;
        }
        fmt::format_to(std::back_inserter(out), "\n}} // namespace {}\n", it.name);
        last_group = it.lexical_close_group;
        have_group = true;
    }
    return out;
}

std::string render_namespace_scope_reopen(const std::vector<MockNamespaceScopeInfo> &chain) {
    std::string out;
    out.reserve(chain.size() * 40);
    for (const auto &ns : chain) {
        if (ns.reopen_prefix.empty()) {
            continue;
        }
        if (ns.is_exported) {
            out += "export ";
        }
        fmt::format_to(std::back_inserter(out), "{} {{\n", ns.reopen_prefix);
    }
    return out;
}

std::string include_literal_for_path(fs::path path) {
    path                = path.lexically_normal();
    std::string literal = path.generic_string();
    for (auto &ch : literal) {
        if (ch == '\\') {
            ch = '/';
        }
    }
    return literal;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::string include_literal_relative_to(const fs::path &including_file, const fs::path &included_file) {
    if (including_file.has_parent_path()) {
        std::error_code ec;
        const fs::path  directory = including_file.parent_path();
        fs::path        relative  = fs::relative(included_file, directory, ec);
        if (!ec && !relative.empty()) {
            // The compiler resolves ".." through symlinks, but Ninja removes it
            // from the text of a dependency. Name the file directly when the two
            // disagree.
            const fs::path lexical = included_file.lexically_normal().lexically_relative(fs::absolute(directory, ec).lexically_normal());
            if (!included_file.is_absolute() || relative == lexical) {
                return include_literal_for_path(relative);
            }
        }
    }
    return include_literal_for_path(included_file);
}

bool names_same_file(const fs::path &lhs, const fs::path &rhs) {
    std::error_code ec;
    return fs::equivalent(lhs, rhs, ec) && !ec;
}

bool is_include_root(const std::vector<std::string> &clang_args, const fs::path &directory) {
    const auto names_directory = [&](std::string_view root) { return !root.empty() && names_same_file(fs::path(root), directory); };
    for (std::size_t i = 0; i < clang_args.size(); ++i) {
        const std::string_view arg = clang_args[i];
        for (const std::string_view flag : {"-iquote", "-isystem", "-I"}) {
            if (!arg.starts_with(flag)) {
                continue;
            }
            if (names_directory(arg.size() > flag.size() ? arg.substr(flag.size())
                                                         : (i + 1 < clang_args.size() ? std::string_view{clang_args[i + 1]} : ""))) {
                return true;
            }
        }
    }
    return false;
}

// `suffix` is the part of `header` that starts at the directory of the relative
// `context_source`. Another directory of the same name can hold a different
// file, so extend the suffix until it names the header below the root that the
// context's path starts from. Returns an empty string when no suffix does.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::string checked_context_include(const CollectorOptions &opts, const fs::path &scan_source, const fs::path &context_source,
                                    const std::string &header, std::size_t suffix) {
    std::error_code   ec;
    std::string       shortened   = header.substr(suffix);
    const std::string source_path = fs::absolute(scan_source, ec).lexically_normal().generic_string();
    const std::string source_tail = "/" + context_source.lexically_normal().generic_string();
    if (ec || !source_path.ends_with(source_tail)) {
        return shortened;
    }

    const fs::path root      = source_path.substr(0, source_path.size() - source_tail.size() + 1);
    const bool     ambiguous = fs::exists(root / shortened, ec);
    if (ambiguous && names_same_file(root / shortened, header)) {
        return shortened;
    }

    // A generated header lies below another include root, such as Bazel's output tree.
    if (!ambiguous && is_include_root(opts.clang_args, suffix > 1 ? header.substr(0, suffix - 1) : "/")) {
        return shortened;
    }

    for (std::size_t begin = suffix; begin > 1;) {
        const auto slash = header.rfind('/', begin - 2);
        begin            = slash == std::string::npos ? 0 : slash + 1;

        const fs::path candidate = header.substr(begin);
        if (candidate.is_relative() && names_same_file(root / candidate, header)) {
            return candidate.generic_string();
        }
    }
    return ambiguous ? std::string{} : shortened;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
std::string additive_header_include(const CollectorOptions &opts, std::size_t scan_index, const fs::path &registration_output,
                                    const fs::path &scan_source, const fs::path &header) {
    const std::string normalized_header = header.lexically_normal().generic_string();
    if (scan_index < opts.compile_context_ids.size()) {
        const std::string &context_id = opts.compile_context_ids[scan_index];
        // Compile-context IDs are "<target-id>:<source>". Use the first
        // delimiter so a Windows drive colon remains part of the source path.
        if (const auto separator = context_id.find(':'); separator != std::string::npos) {
            const fs::path    context_source = context_id.substr(separator + 1);
            const std::string context_parent = context_source.parent_path().lexically_normal().generic_string();
            if (!context_parent.empty() && context_parent != "." && !context_source.is_absolute()) {
                // Anchor the match on a path-component boundary: "src/" must
                // not match inside "mysrc/".
                const std::string context_marker = context_parent + "/";
                if (normalized_header.starts_with(context_marker)) {
                    return include_literal_for_path(normalized_header);
                }
                if (const auto marker = normalized_header.rfind("/" + context_marker); marker != std::string::npos) {
                    const std::string include = checked_context_include(opts, scan_source, context_source, normalized_header, marker + 1);
                    if (!include.empty()) {
                        return include_literal_for_path(include);
                    }
                }
            }
        }
    }

    if (opts.source_root.has_value() && !opts.source_root->empty() && opts.source_root->is_relative()) {
        std::error_code ec;
        fs::path        relative = fs::relative(header, *opts.source_root, ec);
        if (!ec && !relative.empty() && *relative.begin() != "..") {
            return include_literal_for_path(relative);
        }

        // Hermetic build sandboxes may expose the repository through a different
        // absolute mount while preserving the source-root directory name. Recover
        // the stable repository-relative suffix instead of leaking that mount into
        // a generated include.
        const std::string root_marker = "/" + opts.source_root->filename().generic_string() + "/";
        if (const auto marker = normalized_header.rfind(root_marker); marker != std::string::npos) {
            return include_literal_for_path(normalized_header.substr(marker + root_marker.size()));
        }

        const std::string source_parent = scan_source.parent_path().lexically_normal().generic_string();
        if (!source_parent.empty() && source_parent != ".") {
            const std::string parent_marker = "/" + source_parent + "/";
            if (const auto marker = normalized_header.rfind(parent_marker); marker != std::string::npos) {
                return include_literal_for_path(normalized_header.substr(marker + 1));
            }
        }
    }
    return include_literal_relative_to(registration_output, header);
}

struct HeaderMockPublicHeaderRenderSpec {
    fs::path    definitions_source_path;
    fs::path    public_header_output_path;
    fs::path    registry_header_output_path;
    fs::path    implementation_header_output_path;
    std::string mock_api_header;
    bool        include_definitions_source          = true;
    bool        suppress_gentest_auto_mock_include  = true;
    bool        suppress_gentest_expect_call_macros = false;
};

std::string render_header_mock_public_header(const HeaderMockPublicHeaderRenderSpec &spec) {
    const std::string defs_include =
        spec.include_definitions_source ? include_literal_for_path(spec.definitions_source_path) : std::string{};
    const std::string registry_include = include_literal_relative_to(spec.public_header_output_path, spec.registry_header_output_path);
    const std::string impl_include = include_literal_relative_to(spec.public_header_output_path, spec.implementation_header_output_path);
    const std::string api_header =
        spec.include_definitions_source && spec.mock_api_header.empty() ? std::string{"gentest/mock.h"} : spec.mock_api_header;
    std::string header;
    header.reserve(defs_include.size() + registry_include.size() + impl_include.size() + api_header.size() + 240);
    header.append("// This file is auto-generated by gentest_codegen.\n"
                  "// Do not edit manually.\n"
                  "#pragma once\n\n");
    if (spec.include_definitions_source && spec.suppress_gentest_auto_mock_include) {
        header.append("#define GENTEST_NO_AUTO_MOCK_INCLUDE 1\n");
    }
    if (spec.include_definitions_source && spec.suppress_gentest_expect_call_macros) {
        header.append("#define GENTEST_NO_EXPECT_CALL_MACROS 1\n");
    }
    if (spec.include_definitions_source) {
        fmt::format_to(std::back_inserter(header), "#include \"{}\"\n#include \"{}\"\n", api_header, defs_include);
    }
    if (spec.include_definitions_source && spec.suppress_gentest_expect_call_macros) {
        header.append("#undef GENTEST_NO_EXPECT_CALL_MACROS\n");
    }
    if (spec.include_definitions_source && spec.suppress_gentest_auto_mock_include) {
        header.append("#undef GENTEST_NO_AUTO_MOCK_INCLUDE\n");
    }
    fmt::format_to(std::back_inserter(header), "\n#include \"{}\"\n#include \"{}\"\n", registry_include, impl_include);
    return header;
}

std::optional<std::string> render_module_wrapper_source(const fs::path &source_path, const std::vector<const MockClassInfo *> &source_mocks,
                                                        bool needs_mock_codegen_include, std::string_view registration_header_name,
                                                        RegistrationSupport support) {
    std::string raw_original;
    if (!read_file(source_path, raw_original)) {
        log_err("gentest_codegen: failed to read module source '{}'\n", source_path.string());
        return std::nullopt;
    }
    std::string original = normalize_scan_module_preamble_source(raw_original);

    const SourceMockCodegenIncludes manual_includes                   = scan_source_mock_codegen_includes(original);
    const bool                      has_manual_mock_codegen_includes  = manual_includes.has_any_manual_codegen();
    const bool                      needs_global_mock_codegen_include = needs_mock_codegen_include && !has_manual_mock_codegen_includes;
    const bool needs_mock_api_import = !source_mocks.empty() && !needs_global_mock_codegen_include && !has_manual_mock_codegen_includes;
    const bool needs_mock_api_include =
        (!source_mocks.empty() || needs_mock_codegen_include || has_manual_mock_codegen_includes) && !needs_mock_api_import;
    const bool needs_registration_header = !registration_header_name.empty();
    if (source_mocks.empty() && !needs_global_mock_codegen_include && !needs_mock_api_include && !needs_registration_header) {
        return original;
    }

    std::map<std::size_t, std::vector<const MockClassInfo *>> mocks_by_offset;
    std::size_t                                               reserve_extra = 0;
    for (const auto *mock : source_mocks) {
        if (mock == nullptr) {
            continue;
        }
        if (!mock->attachment_insertion_offset.has_value()) {
            log_err("gentest_codegen: missing module attachment insertion offset for '{}'\n", mock->qualified_name);
            return std::nullopt;
        }
        const std::size_t offset = *mock->attachment_insertion_offset;
        if (offset > original.size()) {
            log_err("gentest_codegen: invalid module attachment insertion offset {} for '{}'\n", offset, mock->qualified_name);
            return std::nullopt;
        }
        mocks_by_offset[offset].push_back(mock);
        reserve_extra += mock->qualified_name.size() * 4 + 512;
    }
    std::optional<ModuleGlobalFragmentInsertLocation> global_include_location;
    if (needs_global_mock_codegen_include || needs_mock_api_include || needs_registration_header) {
        global_include_location = find_module_global_fragment_insert_location(original);
        if (!global_include_location.has_value()) {
            log_err("gentest_codegen: failed to locate module global-fragment insertion point in '{}'\n", source_path.string());
            return std::nullopt;
        }
        reserve_extra += 256;
        if (global_include_location->synthesize_global_fragment) {
            reserve_extra += 16;
        }
        if (needs_registration_header) {
            reserve_extra += registration_header_name.size() + 256;
        }
        if (needs_mock_api_include) {
            reserve_extra += 96;
        }
    }
    std::optional<std::size_t> mock_api_import_offset;
    if (needs_mock_api_import) {
        mock_api_import_offset = find_module_purview_import_insert_offset(original);
        if (!mock_api_import_offset.has_value()) {
            log_err("gentest_codegen: failed to locate module import insertion point in '{}'\n", source_path.string());
            return std::nullopt;
        }
        reserve_extra += 80;
    }

    if (mocks_by_offset.empty() && !global_include_location.has_value() && !mock_api_import_offset.has_value() &&
        !needs_registration_header) {
        return original;
    }

    std::string rendered;
    rendered.reserve(original.size() + reserve_extra);
    const std::vector<SourceMockCodegenIncludes::Range> empty_skipped_ranges;
    const auto                                         &skipped_manual_codegen_ranges =
        has_manual_mock_codegen_includes ? empty_skipped_ranges : manual_includes.manual_codegen_include_ranges;

    std::size_t       cursor        = 0;
    std::size_t       skipped_idx   = 0;
    const std::size_t import_offset = mock_api_import_offset.value_or(original.size() + 1);

    if (global_include_location.has_value()) {
        if (global_include_location->offset > original.size()) {
            log_err("gentest_codegen: invalid module global-fragment insertion offset {} in '{}'\n", global_include_location->offset,
                    source_path.string());
            return std::nullopt;
        }
        append_original_segment_skipping_ranges(rendered, original, cursor, global_include_location->offset, skipped_manual_codegen_ranges,
                                                skipped_idx);
        if (global_include_location->synthesize_global_fragment) {
            rendered.append("module;\n");
        }
        if (needs_registration_header) {
            rendered.append(render_module_registration_support_include_block(support));
            rendered.push_back('\n');
        }
        if (needs_mock_api_include) {
            rendered.append(render_module_mock_api_include_block());
            rendered.push_back('\n');
        }
        if (needs_global_mock_codegen_include) {
            rendered.append(render_module_mock_codegen_include_block());
            rendered.push_back('\n');
        }
    }

    if (mock_api_import_offset.has_value()) {
        if (*mock_api_import_offset > original.size()) {
            log_err("gentest_codegen: invalid module import insertion offset {} in '{}'\n", *mock_api_import_offset, source_path.string());
            return std::nullopt;
        }
        if (global_include_location.has_value() && global_include_location->offset > *mock_api_import_offset) {
            log_err("gentest_codegen: module import insertion point precedes global include insertion in '{}'\n", source_path.string());
            return std::nullopt;
        }
        append_original_segment_skipping_ranges(rendered, original, cursor, *mock_api_import_offset, skipped_manual_codegen_ranges,
                                                skipped_idx);
        rendered.append(render_module_mock_api_import_block());
        rendered.push_back('\n');
    }

    for (auto &[offset, group] : mocks_by_offset) {
        if (mock_api_import_offset.has_value() && offset < import_offset) {
            log_err("gentest_codegen: module attachment insertion precedes mock API import in '{}'\n", source_path.string());
            return std::nullopt;
        }
        if (offset < cursor || offset > original.size()) {
            log_err("gentest_codegen: invalid module attachment insertion order in '{}'\n", source_path.string());
            return std::nullopt;
        }
        append_original_segment_skipping_ranges(rendered, original, cursor, offset, skipped_manual_codegen_ranges, skipped_idx);
        std::ranges::sort(group, {}, [](const MockClassInfo *mock) { return mock->qualified_name; });
        const auto &namespace_chain = group.front()->attachment_namespace_chain;
        for (const auto *mock : group) {
            if (!namespace_chains_equal(namespace_chain, mock->attachment_namespace_chain)) {
                log_err("gentest_codegen: inconsistent module attachment namespace scope at offset {} in '{}'\n", offset,
                        source_path.string());
                return std::nullopt;
            }
        }
        if (!namespace_chain.empty()) {
            rendered.append(render_namespace_scope_close(namespace_chain));
        }
        rendered.push_back('\n');
        for (const auto *mock : group) {
            rendered.append(render::render_module_mock_attachment(*mock));
            rendered.push_back('\n');
        }
        if (!namespace_chain.empty()) {
            rendered.append(render_namespace_scope_reopen(namespace_chain));
        }
        cursor = offset;
    }

    append_original_segment_skipping_ranges(rendered, original, cursor, original.size(), skipped_manual_codegen_ranges, skipped_idx);
    if (needs_registration_header) {
        rendered.append(render_module_registration_include_block(registration_header_name));
    }
    return normalize_scan_module_preamble_source(rendered);
}

std::string render_module_importer_registration_source(std::string_view module_name, std::string_view registration_header_name,
                                                       bool has_registrations, RegistrationSupport support, bool shared_registration) {
    std::string rendered;
    rendered.reserve(module_name.size() + registration_header_name.size() + 640);
    rendered.append("// This file is auto-generated by gentest_codegen.\n");
    rendered.append("// Do not edit manually.\n\n");
    if (shared_registration) {
        rendered.append(R"CPP(#include "gentest/detail/runtime_config.h"

#include <coroutine>
#include <cstddef>
#include <cstdlib>

import gentest_registration;

static_assert(gentest::detail::exceptions_enabled == (GENTEST_EXCEPTIONS_ENABLED != 0),
              "gentest registration and tests must use the same exception settings");
)CPP");
    } else {
        rendered.append(render_module_registration_support_include_block(support));
    }
    rendered.append("\nimport ");
    rendered.append(module_name);
    rendered.append(";\n\n");
    if (has_registrations) {
        rendered.append("#define GENTEST_TU_REGISTRATION_HEADER_NO_PREAMBLE 1\n");
        rendered.append("#include \"");
        rendered.append(registration_header_name);
        rendered.append("\"\n");
        rendered.append("#undef GENTEST_TU_REGISTRATION_HEADER_NO_PREAMBLE\n");
    } else {
        rendered.append("// No gentest registrations were discovered for this module interface.\n");
    }
    return rendered;
}

auto make_unique_tmp_path(const fs::path &path) -> fs::path {
    auto current_process_id = []() -> std::uint32_t {
#if defined(_WIN32)
        return static_cast<std::uint32_t>(::_getpid());
#else
        return static_cast<std::uint32_t>(::getpid());
#endif
    };
    static std::atomic<std::uint32_t> seq{0};
    const std::uint32_t               nonce    = seq.fetch_add(1u, std::memory_order_relaxed);
    const std::uint32_t               pid      = current_process_id();
    fs::path                          tmp_path = path;
    // Keep temp suffix short to avoid MAX_PATH failures on Windows for long output paths.
    tmp_path += fmt::format(".tmp.{:06x}.{:06x}", pid & 0xFFFFFFu, nonce & 0xFFFFFFu);
    return tmp_path;
}

auto make_short_unique_tmp_path_near(const fs::path &path) -> fs::path {
    auto current_process_id = []() -> std::uint32_t {
#if defined(_WIN32)
        return static_cast<std::uint32_t>(::_getpid());
#else
        return static_cast<std::uint32_t>(::getpid());
#endif
    };
    static std::atomic<std::uint32_t> seq{0};
    const std::uint32_t               nonce = seq.fetch_add(1u, std::memory_order_relaxed);
    const std::uint32_t               pid   = current_process_id();
    fs::path                          tmp_path;
    if (path.has_parent_path()) {
        tmp_path = path.parent_path();
    }
    tmp_path /= fmt::format(".gtmp.{:06x}.{:06x}", pid & 0xFFFFFFu, nonce & 0xFFFFFFu);
    return tmp_path;
}

bool read_file(const fs::path &path, std::string &out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    return !in.bad();
}

} // namespace

bool write_file_atomic_if_changed(const fs::path &path, std::string_view content) {
    std::string existing;
    if (read_file(path, existing) && existing == content) {
        return true;
    }

    auto write_file_direct = [&](const fs::path &target_path) -> bool {
        std::ofstream out(target_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            log_err("gentest_codegen: failed to open output file '{}'\n", target_path.string());
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.close();
        if (!out) {
            log_err("gentest_codegen: failed to write output file '{}'\n", target_path.string());
            return false;
        }
        return true;
    };

    auto try_write_tmp = [&](const fs::path &tmp_path) -> bool {
        std::ofstream out(tmp_path, std::ios::binary | std::ios::trunc);
        if (!out) {
            return false;
        }
        out.write(content.data(), static_cast<std::streamsize>(content.size()));
        out.close();
        return static_cast<bool>(out);
    };

    fs::path tmp_path = make_unique_tmp_path(path);
    if (!try_write_tmp(tmp_path)) {
        // Some Windows paths can open the final file but fail once full filename + temp suffix is appended.
        tmp_path = make_short_unique_tmp_path_near(path);
        if (!try_write_tmp(tmp_path)) {
            return write_file_direct(path);
        }
    }

    std::error_code ec;
    fs::rename(tmp_path, path, ec);
    if (ec) {
        std::error_code remove_ec;
        fs::remove(path, remove_ec);
        ec.clear();
        fs::rename(tmp_path, path, ec);
        if (ec) {
            if (write_file_direct(path)) {
                std::error_code cleanup_ec;
                fs::remove(tmp_path, cleanup_ec);
                return true;
            }
            log_err("gentest_codegen: failed to replace output file '{}': {}\n", path.string(), ec.message());
            std::error_code cleanup_ec;
            fs::remove(tmp_path, cleanup_ec);
            return false;
        }
    }

    return true;
}

namespace {

bool ensure_parent_dir(const fs::path &path) {
    if (!path.has_parent_path()) {
        return true;
    }
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (ec) {
        log_err("gentest_codegen: failed to create directory '{}': {}\n", path.parent_path().string(), ec.message());
        return false;
    }
    return true;
}

std::string registration_hash(const CollectorOptions &opts, const fs::path &file, std::string_view contents) {
    llvm::SHA256 hash;
    hash.update(opts.artifact_manifest_path.generic_string());
    hash.update(llvm::StringRef("\0", 1));
    hash.update(file.filename().generic_string());
    hash.update(llvm::StringRef("\0", 1));
    hash.update(llvm::StringRef(contents.data(), contents.size()));
    return llvm::toHex(hash.final());
}

using OutputHashes = std::map<std::string, std::string>;

bool prune_registrations(const CollectorOptions &opts, const OutputHashes &current) {
    const auto     &manifest = opts.artifact_manifest_path;
    std::error_code ec;
    std::string     previous;
    if (!fs::is_regular_file(fs::symlink_status(manifest, ec)) || !read_file(manifest, previous)) {
        return true;
    }
    auto parsed = llvm::json::parse(previous);
    if (!parsed) {
        llvm::consumeError(parsed.takeError());
        return true;
    }
    const auto *root  = parsed->getAsObject();
    const auto *owned = root ? root->getObject("registration_hashes") : nullptr;
    if (!owned || root->getString("schema").value_or("").str() != artifact_manifest::kSchema) {
        return true;
    }

    // Never use a path from the previous build outside the manifest directory.
    for (const auto &[key, value] : *owned) {
        const std::string name = llvm::StringRef(key).str();
        if (current.contains(name) || !name.starts_with("tu_") || name.find_first_of("/\\:") != std::string::npos ||
            name.find('\0') != std::string::npos ||
            !(name.ends_with(".registration.gentest.cpp") || name.ends_with(".header_registration.gentest.cpp") ||
              name.ends_with(".gentest.h"))) {
            continue;
        }
        const auto candidate = manifest.parent_path() / name;
        if (!fs::is_regular_file(fs::symlink_status(candidate, ec))) {
            continue;
        }

        // A case-only rename can still refer to the live output on Windows or macOS.
        const auto aliases = [&](const auto &other) { return fs::equivalent(candidate, other, ec); };
        if (std::ranges::any_of(current, [&](const auto &entry) { return aliases(manifest.parent_path() / entry.first); }) ||
            std::ranges::any_of(opts.sources, aliases)) {
            continue;
        }
        std::string contents;
        if (!read_file(candidate, contents) || !contents.starts_with("// This file is auto-generated by gentest_codegen.") ||
            value.getAsString() != registration_hash(opts, candidate, contents)) {
            continue;
        }
        fs::remove(candidate, ec);
        if (ec) {
            log_err("gentest_codegen: failed to remove obsolete registration '{}': {}\n", candidate.string(), ec.message());
            return false;
        }
    }
    return true;
}

bool publish_manifest(const CollectorOptions &opts, std::string &manifest, const RegistrationInventory &inventory) {
    manifest.append("  ]");
    if (!inventory.empty()) {
        OutputHashes current;
        const auto   record = [&](const fs::path &file, const std::string &hash) {
            const auto      directory = opts.artifact_manifest_path.parent_path();
            std::error_code ec;
            if (file.parent_path() == directory || fs::equivalent(file.parent_path(), directory, ec)) {
                current.emplace(file.filename().generic_string(), hash);
            }
        };
        for (std::size_t idx = 0; idx < inventory.size(); ++idx) {
            if (opts.module_registration_outputs.empty()) {
                record(resolve_header_registration_output(opts, idx), inventory[idx].source_hash);
            } else {
                record(resolve_module_registration_output(opts, idx), inventory[idx].source_hash);
                record(resolve_tu_header_output(opts, idx), inventory[idx].header_hash);
            }
        }
        // Never retire files unless every live output is accounted for.
        const auto expected = inventory.size() * (opts.module_registration_outputs.empty() ? 1U : 2U);
        if (current.size() != expected) {
            current.clear();
        } else if (!prune_registrations(opts, current)) {
            return false;
        }
        manifest.append(",\n  \"registration_hashes\": {");
        for (const auto &[name, hash] : current) {
            fmt::format_to(std::back_inserter(manifest), "{}\n    \"{}\": \"{}\"", manifest.back() == '{' ? "" : ",",
                           render::escape_string(name), hash);
        }
        manifest.append("\n  }");
    }
    manifest.append("\n}\n");
    return write_file_atomic_if_changed(opts.artifact_manifest_path, manifest);
}

bool write_module_registration_manifest(const CollectorOptions &opts, const RegistrationInventory &inventory) {
    if (opts.artifact_manifest_path.empty()) {
        return true;
    }
    if (opts.module_registration_outputs.empty()) {
        return true;
    }
    if (!ensure_parent_dir(opts.artifact_manifest_path)) {
        return false;
    }

    std::string manifest;
    manifest.reserve(opts.sources.size() * 700 + 140);
    fmt::format_to(std::back_inserter(manifest), "{{\n  \"schema\": \"{}\",\n  \"sources\": [\n", artifact_manifest::kSchema);
    for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
        const fs::path    source_path{opts.sources[idx]};
        const fs::path    registration_output = resolve_module_registration_output(opts, idx);
        const auto        module_it           = opts.module_interface_names_by_source.find(opts.sources[idx]);
        const std::string module_name = module_it != opts.module_interface_names_by_source.end() ? module_it->second : std::string{};
        const std::string context_id  = compile_context_id_for(opts, idx);
        const std::string comma       = idx + 1 == opts.sources.size() ? "" : ",";
        fmt::format_to(std::back_inserter(manifest),
                       "    {{\n"
                       "      \"source\": \"{}\",\n"
                       "      \"kind\": \"{}\",\n"
                       "      \"module\": \"{}\",\n"
                       "      \"partition\": null,\n"
                       "      \"compile_context_id\": \"{}\",\n"
                       "      \"registration_output\": \"{}\"\n"
                       "    }}{}\n",
                       render::escape_string(source_path.generic_string()), "module-primary-interface", render::escape_string(module_name),
                       render::escape_string(context_id), render::escape_string(registration_output.generic_string()), comma);
    }
    manifest.append("  ],\n  \"artifacts\": [\n");
    for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
        const fs::path    source_path{opts.sources[idx]};
        const fs::path    registration_output = resolve_module_registration_output(opts, idx);
        const fs::path    header_output       = resolve_tu_header_output(opts, idx);
        const auto        module_it           = opts.module_interface_names_by_source.find(opts.sources[idx]);
        const std::string module_name = module_it != opts.module_interface_names_by_source.end() ? module_it->second : std::string{};
        const std::string include_dir = header_output.has_parent_path() ? header_output.parent_path().generic_string() : std::string{"."};
        const std::string context_id  = compile_context_id_for(opts, idx);
        const std::string comma       = idx + 1 == opts.sources.size() ? "" : ",";
        fmt::format_to(std::back_inserter(manifest),
                       "    {{\n"
                       "      \"path\": \"{}\",\n"
                       "      \"role\": \"registration\",\n"
                       "      \"compile_as\": \"cxx-module-importer-registration\",\n"
                       "      \"module\": \"{}\",\n"
                       "      \"imports\": [\"{}\"],\n"
                       "      \"owner_source\": \"{}\",\n"
                       "      \"target_attachment\": \"private-generated-source\",\n"
                       "      \"compile_context_id\": \"{}\",\n"
                       "      \"requires_module_scan\": true,\n"
                       "      \"generated_include_dirs\": [\"{}\"],\n"
                       "      \"generated_headers\": [\"{}\"],\n"
                       "      \"depfile\": \"{}\"\n"
                       "    }}{}\n",
                       render::escape_string(registration_output.generic_string()), render::escape_string(module_name),
                       render::escape_string(module_name), render::escape_string(source_path.generic_string()),
                       render::escape_string(context_id), render::escape_string(include_dir),
                       render::escape_string(header_output.generic_string()),
                       opts.depfile_path ? render::escape_string(opts.depfile_path->generic_string()) : std::string{}, comma);
    }
    return publish_manifest(opts, manifest, inventory);
}

bool write_header_registration_manifest(const CollectorOptions &opts, const RegistrationInventory &inventory) {
    if (opts.artifact_manifest_path.empty() || opts.header_registration_outputs.empty()) {
        return true;
    }
    if (opts.compile_context_fingerprints.size() != opts.sources.size()) {
        log_err("gentest_codegen: header registration manifest expected {} compile-context fingerprints, got {}\n", opts.sources.size(),
                opts.compile_context_fingerprints.size());
        return false;
    }
    if (!ensure_parent_dir(opts.artifact_manifest_path)) {
        return false;
    }

    std::string manifest;
    manifest.reserve(opts.sources.size() * 900 + 140);
    fmt::format_to(std::back_inserter(manifest), "{{\n  \"schema\": \"{}\",\n  \"sources\": [\n", artifact_manifest::kSchema);
    for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
        const fs::path    source_path         = opts.sources[idx];
        const fs::path    registration_output = resolve_header_registration_output(opts, idx);
        const std::string context_id          = compile_context_id_for(opts, idx);
        const std::string slot_kind           = idx < opts.scan_slot_kinds.size() ? opts.scan_slot_kinds[idx] : std::string{"authored-tu"};
        const std::string comma               = idx + 1 == opts.sources.size() ? "" : ",";
        fmt::format_to(std::back_inserter(manifest),
                       "    {{\n"
                       "      \"source\": \"{}\",\n"
                       "      \"kind\": \"cxx-header-declaration-registration\",\n"
                       "      \"scan_source\": \"{}\",\n"
                       "      \"scan_slot_kind\": \"{}\",\n"
                       "      \"compile_context_id\": \"{}\",\n"
                       "      \"compile_context_fingerprint\": \"{}\",\n"
                       "      \"registration_output\": \"{}\"\n"
                       "    }}{}\n",
                       render::escape_string(source_path.generic_string()), render::escape_string(source_path.generic_string()),
                       render::escape_string(slot_kind), render::escape_string(context_id),
                       render::escape_string(opts.compile_context_fingerprints[idx]),
                       render::escape_string(registration_output.generic_string()), comma);
    }
    manifest.append("  ],\n  \"artifacts\": [\n");
    for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
        const fs::path    source_path         = opts.sources[idx];
        const fs::path    registration_output = resolve_header_registration_output(opts, idx);
        const std::string context_id          = compile_context_id_for(opts, idx);
        const std::string comma               = idx + 1 == opts.sources.size() ? "" : ",";
        fmt::format_to(std::back_inserter(manifest),
                       "    {{\n"
                       "      \"path\": \"{}\",\n"
                       "      \"role\": \"registration\",\n"
                       "      \"compile_as\": \"cxx-header-declaration-registration\",\n"
                       "      \"owner_source\": \"{}\",\n"
                       "      \"target_attachment\": \"append-generated-source\",\n"
                       "      \"compile_context_id\": \"{}\",\n"
                       "      \"compile_context_fingerprint\": \"{}\",\n"
                       "      \"requires_module_scan\": false,\n"
                       "      \"includes_authored_source\": false,\n"
                       "      \"replaces_authored_source\": false,\n"
                       "      \"depfile\": \"{}\"\n"
                       "    }}{}\n",
                       render::escape_string(registration_output.generic_string()), render::escape_string(source_path.generic_string()),
                       render::escape_string(context_id), render::escape_string(opts.compile_context_fingerprints[idx]),
                       opts.depfile_path ? render::escape_string(opts.depfile_path->generic_string()) : std::string{}, comma);
    }
    return publish_manifest(opts, manifest, inventory);
}

} // namespace

bool write_filtered_compdb(const fs::path &input_dir, const fs::path &output_dir, std::string_view config) {
    const auto      input  = input_dir / "compile_commands.json";
    const auto      output = output_dir / "compile_commands.json";
    std::error_code ec;
    if (fs::equivalent(input, output, ec)) {
        log_err("gentest_codegen: refusing to overwrite the input compilation database '{}'\n", input.string());
        return false;
    }

    auto contents = llvm::MemoryBuffer::getFile(input.string());
    if (!contents) {
        log_err("gentest_codegen: failed to read compilation database '{}': {}\n", input.string(), contents.getError().message());
        return false;
    }

    auto parsed = llvm::json::parse((*contents)->getBuffer());
    if (!parsed) {
        log_err("gentest_codegen: failed to parse '{}': {}\n", input.string(), llvm::toString(parsed.takeError()));
        return false;
    }
    auto *entries = parsed->getAsArray();
    if (!entries) {
        log_err("gentest_codegen: expected an array of compile commands in '{}'\n", input.string());
        return false;
    }

    // Keep complete entries in input order, including argument arrays and escaped paths.
    const std::string segment = fmt::format("/{}/", config);
    llvm::json::Array selected;
    for (auto &entry : *entries) {
        const auto *object = entry.getAsObject();
        if (!object)
            continue;
        const auto path = object->getString("output");
        if (!path)
            continue;

        auto normalized = path->str();
        std::ranges::replace(normalized, '\\', '/');

        // Locate the configuration in either CMake object layout. A parent
        // directory can itself be named Debug or Release.
        const std::string_view output    = normalized;
        auto                   separator = output.find(".dir/", output.find("CMakeFiles/"));
        if (separator != std::string_view::npos) {
            separator += std::string_view(".dir").size();
        } else if (const auto short_dir = output.rfind("/.o/"); short_dir != std::string_view::npos) {
            separator = output.find('/', short_dir + 4);
        } else if (output.starts_with(".o/")) {
            separator = output.find('/', 3);
        }
        const bool matches = separator == std::string_view::npos ? output.find(segment) != std::string_view::npos
                                                                 : output.substr(separator).starts_with(segment);
        if (matches)
            selected.push_back(std::move(entry));
    }
    if (selected.empty()) {
        log_err("gentest_codegen: '{}' has no compile commands for configuration '{}'\n", input.string(), config);
        return false;
    }

    std::string filtered;
    llvm::raw_string_ostream(filtered) << llvm::json::Value(std::move(selected)) << '\n';
    return ensure_parent_dir(output) && write_file_atomic_if_changed(output, filtered);
}

bool write_artifact_manifest(const CollectorOptions &opts, const RegistrationInventory &inventory) {
    return write_module_registration_manifest(opts, inventory) && write_header_registration_manifest(opts, inventory);
}

bool validate_generated_artifact_outputs(const CollectorOptions &opts, std::string &error) {
    struct GeneratedArtifact {
        std::string canonical_path;
        std::string role;
        std::string owner;
    };
    struct ReservedInput {
        std::string canonical_path;
        std::string role;
        std::string owner;
    };

    error.clear();
    std::vector<GeneratedArtifact> artifacts;
    artifacts.reserve(opts.sources.size() * 4 + opts.mock_domain_registry_outputs.size() + opts.mock_domain_impl_outputs.size() + 8);
    std::vector<ReservedInput> inputs;
    inputs.reserve(opts.sources.size() + opts.explicit_module_sources_by_name.size() + 1);

    auto add_artifact = [&](const fs::path &path, std::string role, std::string owner) {
        if (path.empty()) {
            error = fmt::format("generated artifact output is empty for role '{}' owned by {}", role, owner);
            return false;
        }
        artifacts.push_back(GeneratedArtifact{
            .canonical_path = casefolded_path_key(path),
            .role           = std::move(role),
            .owner          = std::move(owner),
        });
        return true;
    };
    auto add_input = [&](const fs::path &path, std::string role, std::string owner) {
        if (path.empty()) {
            return;
        }
        inputs.push_back(ReservedInput{
            .canonical_path = casefolded_path_key(path),
            .role           = std::move(role),
            .owner          = std::move(owner),
        });
    };

    for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
        add_input(opts.sources[idx], "input source", fmt::format("source slot {} '{}'", idx, opts.sources[idx]));
    }
    if (!opts.mock_manifest_input_path.empty()) {
        add_input(opts.mock_manifest_input_path, "mock manifest input",
                  fmt::format("option '--mock-manifest-input' ('{}')", opts.mock_manifest_input_path.string()));
    }
    for (const auto &[module_name, paths] : opts.explicit_module_sources_by_name) {
        for (const auto &path : paths) {
            add_input(path, "external module source", fmt::format("external module source for '{}' ('{}')", module_name, path.string()));
        }
    }

    auto validate_source_alignment = [&](const std::vector<fs::path> &paths, std::string_view option) {
        if (paths.empty() || paths.size() == opts.sources.size()) {
            return true;
        }
        error = fmt::format("generated artifact output alignment for {} expected {} slot(s), got {}", option, opts.sources.size(),
                            paths.size());
        return false;
    };

    if ((!opts.tu_output_headers.empty() || !opts.header_registration_outputs.empty() || !opts.module_wrapper_outputs.empty() ||
         !opts.module_registration_outputs.empty()) &&
        opts.tu_output_dir.empty()) {
        error = "generated files for inputs require --output-dir";
        return false;
    }
    if (!validate_source_alignment(opts.tu_output_headers, "--tu-header-output") ||
        !validate_source_alignment(opts.header_registration_outputs, "--header-registration-output") ||
        !validate_source_alignment(opts.module_wrapper_outputs, "--module-wrapper-output") ||
        !validate_source_alignment(opts.module_registration_outputs, "--module-registration-output")) {
        return false;
    }

    if (!opts.tu_output_dir.empty() && opts.header_registration_outputs.empty()) {
        for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
            const bool        explicit_header = idx < opts.tu_output_headers.size() && !opts.tu_output_headers[idx].empty();
            const std::string owner           = fmt::format("source slot {} '{}' ({})", idx, opts.sources[idx],
                                                            explicit_header ? "--tu-header-output" : "derived from --output-dir");
            if (!add_artifact(resolve_tu_header_output(opts, idx), "TU registration header", owner)) {
                return false;
            }
        }
    }

    for (std::size_t idx = 0; idx < opts.header_registration_outputs.size(); ++idx) {
        const std::string owner = fmt::format("source slot {} '{}' (--header-registration-output)", idx, opts.sources[idx]);
        if (!add_artifact(opts.header_registration_outputs[idx], "header registration", owner)) {
            return false;
        }
    }
    for (std::size_t idx = 0; idx < opts.module_wrapper_outputs.size(); ++idx) {
        // CMake passes the complete wrapper-output vector for slot alignment,
        // including ordinary TU shims.  Ordinary shims are written by CMake,
        // never by this emitter, so their output paths must not participate in
        // the overwrite check.  Named module inputs are the only sources for
        // which emit() writes a module wrapper itself.
        if (!is_module_interface_source(opts, fs::path{opts.sources[idx]})) {
            continue;
        }
        if (opts.module_wrapper_outputs[idx].empty()) {
            if (opts.module_interface_sources.contains(opts.sources[idx])) {
                error = fmt::format("generated artifact output is empty for role 'module wrapper' owned by source slot {} '{}' "
                                    "(--module-wrapper-output)",
                                    idx, opts.sources[idx]);
                return false;
            }
            continue;
        }
        const std::string owner = fmt::format("source slot {} '{}' (--module-wrapper-output)", idx, opts.sources[idx]);
        if (!add_artifact(opts.module_wrapper_outputs[idx], "module wrapper", owner)) {
            return false;
        }
    }
    for (std::size_t idx = 0; idx < opts.module_registration_outputs.size(); ++idx) {
        const std::string owner = fmt::format("source slot {} '{}' (--module-registration-output)", idx, opts.sources[idx]);
        if (!add_artifact(opts.module_registration_outputs[idx], "module registration", owner)) {
            return false;
        }
    }

    auto add_option_artifact = [&](const fs::path &path, std::string_view role, std::string_view option) {
        if (path.empty()) {
            return true;
        }
        return add_artifact(path, std::string(role), fmt::format("option '{}'", option));
    };
    if (!add_option_artifact(opts.artifact_manifest_path, "artifact manifest", "--artifact-manifest") ||
        !add_option_artifact(opts.mock_registry_path, "mock registry", "--mock-registry") ||
        !add_option_artifact(opts.mock_impl_path, "mock implementation", "--mock-impl") ||
        !add_option_artifact(opts.mock_public_header_path, "mock public header", "--mock-public-header") ||
        !add_option_artifact(opts.mock_aggregate_module_path, "mock aggregate module", "--mock-aggregate-module-output") ||
        !add_option_artifact(opts.mock_manifest_output_path, "mock manifest", "--mock-manifest-output")) {
        return false;
    }
    if (opts.depfile_path.has_value() && !add_option_artifact(*opts.depfile_path, "depfile", "--depfile")) {
        return false;
    }

    if (opts.mock_domain_registry_outputs.size() != opts.mock_domain_impl_outputs.size()) {
        error = fmt::format("generated artifact output alignment for explicit mock domains expected matching registry/implementation "
                            "slots, got {} and {}",
                            opts.mock_domain_registry_outputs.size(), opts.mock_domain_impl_outputs.size());
        return false;
    }
    auto mock_domain_owner = [&](std::size_t idx, std::string_view option) {
        if (idx == 0) {
            return fmt::format("mock output domain slot 0 'header' ({})", option);
        }
        if (idx - 1 < opts.mock_output_domain_modules.size()) {
            return fmt::format("mock output domain slot {} module '{}' ({})", idx, opts.mock_output_domain_modules[idx - 1], option);
        }
        return fmt::format("mock output domain slot {} ({})", idx, option);
    };
    for (std::size_t idx = 0; idx < opts.mock_domain_registry_outputs.size(); ++idx) {
        if (!add_artifact(opts.mock_domain_registry_outputs[idx], "mock domain registry",
                          mock_domain_owner(idx, "--mock-domain-registry-output")) ||
            !add_artifact(opts.mock_domain_impl_outputs[idx], "mock domain implementation",
                          mock_domain_owner(idx, "--mock-domain-impl-output"))) {
            return false;
        }
    }

    std::ranges::sort(inputs, [](const ReservedInput &lhs, const ReservedInput &rhs) {
        return std::tie(lhs.canonical_path, lhs.role, lhs.owner) < std::tie(rhs.canonical_path, rhs.role, rhs.owner);
    });
    for (const auto &artifact : artifacts) {
        const auto input = std::ranges::lower_bound(inputs, artifact.canonical_path, {}, &ReservedInput::canonical_path);
        if (input == inputs.end() || input->canonical_path != artifact.canonical_path) {
            continue;
        }
        error = fmt::format("generated artifact output at canonical path '{}': role '{}' owned by {} conflicts with {} owned by {}",
                            artifact.canonical_path, artifact.role, artifact.owner, input->role, input->owner);
        return false;
    }

    std::ranges::sort(artifacts, [](const GeneratedArtifact &lhs, const GeneratedArtifact &rhs) {
        return std::tie(lhs.canonical_path, lhs.role, lhs.owner) < std::tie(rhs.canonical_path, rhs.role, rhs.owner);
    });
    for (std::size_t idx = 1; idx < artifacts.size(); ++idx) {
        const auto &first  = artifacts[idx - 1];
        const auto &second = artifacts[idx];
        if (first.canonical_path != second.canonical_path) {
            continue;
        }
        if (first.role == second.role && first.owner == second.owner) {
            continue;
        }
        error = fmt::format("generated artifact collision at canonical path '{}': role '{}' owned by {} conflicts with role '{}' "
                            "owned by {}",
                            first.canonical_path, first.role, first.owner, second.role, second.owner);
        if (first.role == "TU registration header" && second.role == "TU registration header") {
            error.append("; multiple sources map to the same TU output header");
        }
        return false;
    }
    return true;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void replace_all(std::string &inout, std::string_view needle, std::string_view replacement) {
    const std::string target{needle};
    const std::string substitute{replacement};
    std::size_t       pos = 0;
    while ((pos = inout.find(target, pos)) != std::string::npos) {
        inout.replace(pos, target.size(), substitute);
        pos += substitute.size();
    }
}

struct RegistrationRenderTemplates {
    std::string wrapper_free_test;
    std::string wrapper_free;
    std::string wrapper_free_fixtures;
    std::string wrapper_free_fixtures_measured;
    std::string wrapper_ephemeral;
    std::string wrapper_stateful;
    std::string case_entry;
    std::string case_table;
    std::string case_registration;
    std::string array_decl_empty;
    std::string array_decl_nonempty;
    std::string forward_decl_line;
    std::string forward_decl_ns;

    [[nodiscard]] render::WrapperTemplates wrapper_templates() const {
        return render::WrapperTemplates{
            .free_test              = wrapper_free_test,
            .free                   = wrapper_free,
            .free_fixtures          = wrapper_free_fixtures,
            .free_fixtures_measured = wrapper_free_fixtures_measured,
            .ephemeral              = wrapper_ephemeral,
            .stateful               = wrapper_stateful,
        };
    }
};

struct RenderedRegistrationCore {
    std::string         forward_decls;
    std::string         trait_decls;
    std::string         wrapper_impls;
    std::string         case_tables;
    std::string         case_registrations;
    std::string         fixture_registrations;
    RegistrationSupport support = RegistrationSupport::Basic;
};

[[nodiscard]] RegistrationRenderTemplates load_registration_render_templates() {
    return RegistrationRenderTemplates{
        .wrapper_free_test              = std::string(tpl::wrapper_free_test),
        .wrapper_free                   = std::string(tpl::wrapper_free),
        .wrapper_free_fixtures          = std::string(tpl::wrapper_free_fixtures_test_prefix) + std::string(tpl::wrapper_free_fixtures),
        .wrapper_free_fixtures_measured = std::string(tpl::wrapper_free_fixtures_measured_prefix) + std::string(tpl::wrapper_free_fixtures),
        .wrapper_ephemeral              = std::string(tpl::wrapper_ephemeral),
        .wrapper_stateful               = std::string(tpl::wrapper_stateful),
        .case_entry                     = std::string(tpl::case_entry),
        .case_table                     = std::string(tpl::case_table),
        .case_registration              = std::string(tpl::case_registration),
        .array_decl_empty               = std::string(tpl::array_decl_empty),
        .array_decl_nonempty            = std::string(tpl::array_decl_nonempty),
        .forward_decl_line              = std::string(tpl::forward_decl_line),
        .forward_decl_ns                = std::string(tpl::forward_decl_ns),
    };
}

// A generated call may need declarations that are private to the test module.
// Keep the full header preamble for that file even when its neighbours can share.
bool needs_importer_headers(const TestCaseInfo &test) {
    return test.call_arguments.find("::") != std::string::npos || !test.overload_pointer_type.empty() || test.is_death ||
           std::ranges::any_of(test.template_args, [](const auto &arg) { return arg.find("::") != std::string::npos; }) ||
           std::ranges::any_of(test.free_fixtures,
                               [](const auto &fixture) { return fixture.type_name.find("std::") != std::string::npos; });
}

[[nodiscard]] RegistrationSupport registration_support(const std::vector<TestCaseInfo> &cases, const std::vector<FixtureDeclInfo> &fixtures,
                                                       bool has_mocks, RegistrationSource source) {
    if (!fixtures.empty() || has_mocks) {
        return RegistrationSupport::Full;
    }
    auto support = RegistrationSupport::Basic;
    for (const auto &test : cases) {
        if (test.is_benchmark || test.is_jitter || !test.fixture_qualified_name.empty() || test.returns_async) {
            return RegistrationSupport::Full;
        }

        if (source == RegistrationSource::ModuleImporter && needs_importer_headers(test)) {
            return RegistrationSupport::Full;
        }

        // Preserve dependencies injected into the mock provider module source.
        if (source == RegistrationSource::ModuleWrapper &&
            (!test.free_fixtures.empty() || test.is_function_template || !test.call_arguments.empty())) {
            return RegistrationSupport::Full;
        }

        for (const auto &fixture : test.free_fixtures) {
            if (fixture.scope != FixtureScope::Local) {
                return RegistrationSupport::Full;
            }
            support = RegistrationSupport::LocalFixtures;
        }
    }
    return support;
}

[[nodiscard]] RenderedRegistrationCore render_registration_core(const std::vector<TestCaseInfo>    &cases,
                                                                const std::vector<FixtureDeclInfo> &fixtures,
                                                                const RegistrationRenderTemplates &templates, bool has_mocks,
                                                                RegistrationSource source) {
    RenderedRegistrationCore core;
    core.support       = registration_support(cases, fixtures, has_mocks, source);
    core.forward_decls = render::render_forward_decls(cases, templates.forward_decl_line, templates.forward_decl_ns);

    auto traits      = render::render_trait_arrays(cases, templates.array_decl_empty, templates.array_decl_nonempty);
    core.trait_decls = std::move(traits.declarations);
    std::vector<std::string> tag_array_names         = std::move(traits.tag_names);
    std::vector<std::string> requirement_array_names = std::move(traits.req_names);

    core.wrapper_impls = render::render_wrappers(cases, templates.wrapper_templates());

    // Clang and MSVC limit the constant evaluation of one variable to about a
    // million steps, which a few thousand cases with long names exceed.
    constexpr std::size_t kCasesPerTable = 64;
    std::size_t           first          = 0;
    do {
        const std::size_t last = std::min(first + kCasesPerTable, cases.size());
        const std::string name = first == 0 ? std::string("kCases") : fmt::format("kCases_{}", first / kCasesPerTable);
        const std::string entries =
            cases.empty() ? std::string("    // No test cases discovered during code generation.\n")
                          : render::render_case_entries(cases, tag_array_names, requirement_array_names, templates.case_entry, first, last);
        fmt::format_to(std::back_inserter(core.case_tables), fmt::runtime(templates.case_table), fmt::arg("count", last - first),
                       fmt::arg("name", name), fmt::arg("entries", entries));
        fmt::format_to(std::back_inserter(core.case_registrations), fmt::runtime(templates.case_registration), fmt::arg("name", name));
        first = last;
    } while (first < cases.size());

    core.fixture_registrations = render::render_fixture_registrations(fixtures);
    return core;
}

// Replaces every known {{NAME}} placeholder of a template in one left-to-right
// pass. Substituted text is appended verbatim and never rescanned, so user
// text that happens to contain "{{CASE_TABLES}}" (a test name, a parameter
// string) is emitted as written.
[[nodiscard]] std::string substitute_placeholders(std::string_view                                               text,
                                                  std::span<const std::pair<std::string_view, std::string_view>> values) {
    std::size_t substituted_size = text.size();
    for (const auto &[name, value] : values) {
        substituted_size += value.size();
    }
    std::string out;
    out.reserve(substituted_size);
    std::size_t cursor = 0;
    while (cursor < text.size()) {
        const std::size_t open = text.find("{{", cursor);
        if (open == std::string_view::npos) {
            break;
        }
        const std::size_t close = text.find("}}", open + 2);
        if (close == std::string_view::npos) {
            break;
        }
        const std::string_view name  = text.substr(open + 2, close - open - 2);
        const auto             match = std::ranges::find_if(values, [&](const auto &entry) { return entry.first == name; });
        if (match == values.end()) {
            // Not a placeholder (for example an empty initializer "{{}}").
            out.append(text.substr(cursor, open + 2 - cursor));
            cursor = open + 2;
            continue;
        }
        out.append(text.substr(cursor, open - cursor));
        out.append(match->second);
        cursor = close + 2;
    }
    out.append(text.substr(cursor));
    return out;
}

void apply_registration_core(std::string &output, const RenderedRegistrationCore &core, std::string_view register_fn, bool shared = false) {
    const auto  preamble = registration_preamble(core.support);
    std::string helpers;
    if (core.support != RegistrationSupport::Basic) {
        helpers += tpl::wrapper_support_common;
    }
    if (core.support == RegistrationSupport::Full) {
        helpers += tpl::wrapper_support_full;
    }

    // Change only built-in templates, never user names, expressions or paths.
    if (shared) {
        replace_all(output, "std::", "::gentest::detail::registration_std::");
        replace_all(helpers, "std::", "::gentest::detail::registration_std::");
    }

    // Template partials are trusted text that itself contains placeholders:
    // expand them first. Generated and user-derived text is only inserted by
    // the second pass and is therefore never scanned for placeholders.
    const std::array<std::pair<std::string_view, std::string_view>, 3> partials{{
        {"REGISTRATION_PREAMBLE", preamble},
        {"WRAPPER_SUPPORT_COMMON", helpers},
        {"REGISTRATION_COMMON", tpl::registration_common},
    }};
    output                     = substitute_placeholders(output, partials);
    const bool global_wrappers = output.find("{{GLOBAL_WRAPPER_IMPLS}}") != std::string::npos;
    const std::array<std::pair<std::string_view, std::string_view>, 8> values{{
        {"FORWARD_DECLS", core.forward_decls},
        {"TRAIT_DECLS", core.trait_decls},
        {"GLOBAL_WRAPPER_IMPLS", core.wrapper_impls},
        {"WRAPPER_IMPLS", global_wrappers ? std::string_view{} : std::string_view{core.wrapper_impls}},
        {"CASE_TABLES", core.case_tables},
        {"FIXTURE_REGISTRATIONS", core.fixture_registrations},
        {"CASE_REGISTRATIONS", core.case_registrations},
        {"REGISTER_FN", register_fn},
    }};
    output = substitute_placeholders(output, values);
}

int emit(const CollectorOptions &opts, const std::vector<TestCaseInfo> &cases, const std::vector<FixtureDeclInfo> &fixtures,
         const std::vector<MockClassInfo> &mocks, RegistrationInventory *inventory) {
    std::string artifact_output_error;
    if (!validate_generated_artifact_outputs(opts, artifact_output_error)) {
        log_err("gentest_codegen: {}\n", artifact_output_error);
        return 1;
    }

    if (!opts.tu_output_dir.empty()) {
        if (!ensure_dir(opts.tu_output_dir)) {
            return 1;
        }

        // A symlink and its target can be distinct scan slots. Preserve the owner
        // selected by declaration merging even when both canonical paths agree.
        RenderPaths                    paths(opts);
        std::vector<PerSourceEmitData> slots(opts.sources.size());
        for (const auto &test : cases) {
            auto &data = slots.at(test.scan_slot);
            if (!opts.header_registration_outputs.empty()) {
                if (test.registration_headers.empty() && !test.filename.empty())
                    data.headers.emplace(test.filename);
                for (const auto &header : test.registration_headers) {
                    if (!header.empty())
                        data.headers.emplace(header);
                }
            }
            paths.relativize(data.cases.emplace_back(test).filename);
        }
        for (const auto &fixture : fixtures) {
            auto       &data   = slots.at(fixture.scan_slot);
            const auto &header = fixture.registration_header.empty() ? fixture.filename : fixture.registration_header;
            if (!opts.header_registration_outputs.empty() && !header.empty())
                data.headers.emplace(header);
            paths.relativize(data.fixtures.emplace_back(fixture).filename);
        }

        // Legacy mock discovery identifies the definition and usage files by path.
        std::unordered_map<std::string, std::size_t> source_indices;
        if (!mocks.empty()) {
            for (std::size_t idx = 0; idx < opts.sources.size(); ++idx)
                source_indices.try_emplace(paths.key(opts.sources[idx]), idx);
        }
        std::unordered_map<std::string, std::vector<const MockClassInfo *>> registration_mocks_by_module;
        for (const auto &mock : mocks) {
            if (mock.definition_kind == MockClassInfo::DefinitionKind::NamedModule) {
                if (!opts.module_registration_outputs.empty()) {
                    if (mock.definition_module_name.empty()) {
                        log_err("gentest_codegen: named-module mock '{}' has no definition module name\n", mock.qualified_name);
                        return 1;
                    }
                    registration_mocks_by_module[mock.definition_module_name].push_back(&mock);
                } else if (!mock.definition_file.empty()) {
                    if (const auto it = source_indices.find(paths.key(mock.definition_file)); it != source_indices.end())
                        slots[it->second].direct_module_mocks.push_back(&mock);
                }
            }
            if (mock.definition_kind != MockClassInfo::DefinitionKind::HeaderLike) {
                continue;
            }
            for (const auto &use_file : mock.use_files) {
                if (!use_file.empty()) {
                    if (const auto it = source_indices.find(paths.key(use_file)); it != source_indices.end())
                        slots[it->second].needs_mock_codegen_include = true;
                }
            }
        }
        if (!registration_mocks_by_module.empty()) {
            std::unordered_map<std::string, std::size_t> module_source_indices;
            module_source_indices.reserve(opts.module_interface_names_by_source.size());
            for (std::size_t idx = 0; idx < opts.sources.size(); ++idx) {
                const auto module_it = opts.module_interface_names_by_source.find(opts.sources[idx]);
                if (module_it == opts.module_interface_names_by_source.end() || module_it->second.empty()) {
                    continue;
                }
                const auto emplaced = module_source_indices.emplace(module_it->second, idx);
                if (!emplaced.second && registration_mocks_by_module.contains(module_it->second)) {
                    log_err("gentest_codegen: multiple module registration inputs provide module '{}' for mock registration manifest\n",
                            module_it->second);
                    return 1;
                }
            }
            for (const auto &[module_name, module_mocks] : registration_mocks_by_module) {
                const auto source_it = module_source_indices.find(module_name);
                if (source_it == module_source_indices.end()) {
                    log_err(
                        "gentest_codegen: mock registration manifest references module '{}' but no module registration input provides it\n",
                        module_name);
                    return 1;
                }
                auto &source_mocks = slots[source_it->second].direct_module_mocks;
                source_mocks.insert(source_mocks.end(), module_mocks.begin(), module_mocks.end());
            }
        }
        for (auto &data : slots) {
            std::ranges::sort(data.cases, {}, &TestCaseInfo::display_name);
        }

        const auto templates        = load_registration_render_templates();
        auto       shared_templates = templates;
        if (opts.shared_registration) {
            for (auto *text : {&shared_templates.case_entry, &shared_templates.case_table, &shared_templates.case_registration,
                               &shared_templates.array_decl_empty, &shared_templates.array_decl_nonempty}) {
                replace_all(*text, "std::", "::gentest::detail::registration_std::");
            }
        }

        const std::size_t jobs = resolve_concurrency(opts.sources.size(), opts.jobs);
        if (opts.prune_registrations && inventory) {
            inventory->resize(opts.sources.size());
        }
        std::vector<int> statuses(opts.sources.size(), 0);

        parallel_for(opts.sources.size(), jobs, [&](std::size_t idx) {
            const fs::path source_path(opts.sources[idx]);
            const auto    &data                       = slots[idx];
            const auto    &tu_cases                   = data.cases;
            const auto    &tu_fixtures                = data.fixtures;
            const auto    &source_mocks               = data.direct_module_mocks;
            const bool     needs_mock_codegen_include = data.needs_mock_codegen_include;
            const bool     has_mocks                  = !source_mocks.empty() || needs_mock_codegen_include;
            const bool     module_registration        = is_module_interface_source(opts, source_path);

            if (!opts.header_registration_outputs.empty()) {
                if (module_registration) {
                    log_err("gentest_codegen: --header-registration-output does not support named module source '{}'\n",
                            source_path.string());
                    statuses[idx] = 1;
                    return;
                }
                const fs::path registration_out = resolve_header_registration_output(opts, idx);
                if (!ensure_parent_dir(registration_out)) {
                    statuses[idx] = 1;
                    return;
                }

                std::string registration_source = "// This file is auto-generated by gentest_codegen.\n// Do not edit manually.\n\n";
                if (tu_cases.empty() && tu_fixtures.empty()) {
                    registration_source += "// No gentest registrations were assigned to this translation unit.\n";
                } else {
                    if (data.headers.empty()) {
                        log_err("gentest_codegen: missing declaring header for registration source '{}'\n", registration_out.string());
                        statuses[idx] = 1;
                        return;
                    }
                    for (const auto &header : data.headers) {
                        fmt::format_to(std::back_inserter(registration_source), "#include \"{}\"\n",
                                       additive_header_include(opts, idx, registration_out, source_path, header));
                    }
                    registration_source += '\n';
                    const auto  core = render_registration_core(tu_cases, tu_fixtures, templates, has_mocks, RegistrationSource::Header);
                    std::string body = std::string(tpl::tu_registration_header);
                    replace_all(body, "// This file is auto-generated by gentest_codegen.\n// Do not edit manually.\n\n", "");
                    replace_all(body, "#pragma once\n\n", "");
                    const std::string register_fn = fmt::format("register_tu_{:04d}", static_cast<std::uint32_t>(idx));
                    apply_registration_core(body, core, register_fn);
                    registration_source += body;
                }
                if (inventory && !inventory->empty()) {
                    (*inventory)[idx].source_hash = registration_hash(opts, registration_out, registration_source);
                }
                if (!write_file_atomic_if_changed(registration_out, registration_source)) {
                    statuses[idx] = 1;
                }
                return;
            }

            fs::path header_out = resolve_tu_header_output(opts, idx);
            if (!ensure_parent_dir(header_out)) {
                statuses[idx] = 1;
                return;
            }

            const auto        parsed_idx = parse_tu_index(source_path.filename().string());
            const std::string register_fn =
                fmt::format("register_tu_{:04d}", parsed_idx.has_value() ? *parsed_idx : static_cast<std::uint32_t>(idx));

            const bool          shared = opts.shared_registration && !has_mocks && std::ranges::none_of(tu_cases, needs_importer_headers) &&
                                         std::ranges::none_of(tu_fixtures, [](const auto &fx) {
                                    return fx.registration_type_name.find("std::") != std::string::npos ||
                                           fx.qualified_name.find("std::") != std::string::npos;
                                         });
            RegistrationSupport support = has_mocks ? RegistrationSupport::Full : RegistrationSupport::Basic;
            std::string         header_content;
            if (tu_cases.empty() && tu_fixtures.empty()) {
                header_content = "// This file is auto-generated by gentest_codegen.\n"
                                 "// Do not edit manually.\n\n"
                                 "#pragma once\n\n"
                                 "// No gentest registrations were discovered for this translation unit.\n";
            } else {
                header_content = std::string(tpl::tu_registration_header);
                auto source    = RegistrationSource::Header;
                if (module_registration) {
                    source =
                        opts.module_registration_outputs.empty() ? RegistrationSource::ModuleWrapper : RegistrationSource::ModuleImporter;
                }
                const auto core = render_registration_core(tu_cases, tu_fixtures, shared ? shared_templates : templates, has_mocks, source);
                support         = core.support;
                apply_registration_core(header_content, core, register_fn, shared);
            }

            if (inventory && !inventory->empty()) {
                (*inventory)[idx].header_hash = registration_hash(opts, header_out, header_content);
            }
            if (!write_file_atomic_if_changed(header_out, header_content)) {
                statuses[idx] = 1;
                return;
            }

            if (module_registration) {
                const std::string registration_header_name =
                    (!tu_cases.empty() || !tu_fixtures.empty()) ? header_out.filename().string() : "";
                if (!opts.module_registration_outputs.empty()) {
                    if (needs_mock_codegen_include) {
                        log_err("gentest_codegen: module registration mode does not support header-like mock auto-injection for '{}'\n",
                                source_path.string());
                        statuses[idx] = 1;
                        return;
                    }
                    const auto module_it = opts.module_interface_names_by_source.find(opts.sources[idx]);
                    if (module_it == opts.module_interface_names_by_source.end() || module_it->second.empty()) {
                        log_err("gentest_codegen: missing module name for module registration input '{}'\n", source_path.string());
                        statuses[idx] = 1;
                        return;
                    }
                    if (!source_mocks.empty()) {
                        log_err("gentest_codegen: MODULE_REGISTRATION cannot generate direct mocks owned by named module '{}'; "
                                "export a mock-provider API from the module and attach its generated implementation explicitly\n",
                                module_it->second);
                        statuses[idx] = 1;
                        return;
                    }
                    const fs::path module_registration_out = resolve_module_registration_output(opts, idx);
                    if (!ensure_parent_dir(module_registration_out)) {
                        statuses[idx] = 1;
                        return;
                    }
                    const std::string registration_source = render_module_importer_registration_source(
                        module_it->second, header_out.filename().string(), !tu_cases.empty() || !tu_fixtures.empty(), support, shared);
                    if (inventory && !inventory->empty()) {
                        (*inventory)[idx].source_hash = registration_hash(opts, module_registration_out, registration_source);
                    }
                    if (!write_file_atomic_if_changed(module_registration_out, registration_source)) {
                        statuses[idx] = 1;
                    }
                } else {
                    const auto wrapper_source = render_module_wrapper_source(source_path, source_mocks, needs_mock_codegen_include,
                                                                             registration_header_name, support);
                    if (!wrapper_source.has_value()) {
                        statuses[idx] = 1;
                        return;
                    }
                    const fs::path module_wrapper_out = resolve_module_wrapper_output(opts, idx);
                    if (!ensure_parent_dir(module_wrapper_out)) {
                        statuses[idx] = 1;
                        return;
                    }
                    if (!write_file_atomic_if_changed(module_wrapper_out, *wrapper_source)) {
                        statuses[idx] = 1;
                    }
                }
            }
        });

        if (std::ranges::any_of(statuses, [](int st) { return st != 0; })) {
            return 1;
        }
    }

    const bool have_mock_paths                = !opts.mock_registry_path.empty() && !opts.mock_impl_path.empty();
    const bool mocks_consumed_by_registration = !opts.mock_registration_manifest_path.empty();
    if ((!mocks_consumed_by_registration && !mocks.empty()) || have_mock_paths) {
        if (!have_mock_paths) {
            log_err_raw("gentest_codegen: mock outputs requested but --mock-registry/--mock-impl paths were not provided\n");
            return 1;
        }
        const auto rendered = render::render_mocks(opts, mocks);
        if (!rendered.error.empty()) {
            log_err("gentest_codegen: {}\n", rendered.error);
            return 1;
        }
        render::MockOutputs outputs;
        if (rendered.outputs.has_value()) {
            outputs = *rendered.outputs;
        } else {
            outputs.registry_header       = "#pragma once\n\n// gentest_codegen: no mocks discovered.\n";
            outputs.implementation_header = "// gentest_codegen: no mocks discovered.\n";
        }

        if (!ensure_parent_dir(opts.mock_registry_path) || !ensure_parent_dir(opts.mock_impl_path)) {
            return 1;
        }

        if (!write_file_atomic_if_changed(opts.mock_registry_path, outputs.registry_header)) {
            return 1;
        }
        if (!write_file_atomic_if_changed(opts.mock_impl_path, outputs.implementation_header)) {
            return 1;
        }
        if (!opts.mock_public_header_path.empty()) {
            if (!ensure_parent_dir(opts.mock_public_header_path)) {
                return 1;
            }
            const HeaderMockPublicHeaderRenderSpec public_header_spec{
                .definitions_source_path           = fs::path{opts.sources.front()},
                .public_header_output_path         = opts.mock_public_header_path,
                .registry_header_output_path       = opts.mock_registry_path,
                .implementation_header_output_path = opts.mock_impl_path,
                .mock_api_header            = opts.mock_backend == MockBackend::Gentest ? std::string{"gentest/mock.h"} : std::string{},
                .include_definitions_source = opts.mock_backend == MockBackend::Gentest,
                .suppress_gentest_auto_mock_include  = true,
                .suppress_gentest_expect_call_macros = false,
            };
            const std::string public_header = render_header_mock_public_header(public_header_spec);
            if (!write_file_atomic_if_changed(opts.mock_public_header_path, public_header)) {
                return 1;
            }
        }
        for (const auto &file : outputs.additional_files) {
            if (!ensure_parent_dir(file.path)) {
                return 1;
            }
            if (!write_file_atomic_if_changed(file.path, file.content)) {
                return 1;
            }
        }
    }

    return 0;
}

} // namespace gentest::codegen
