#include "discovery_cache.hpp"

#include "cache_snapshot.hpp"

#include <clang/Basic/Version.h>
#include <clang/Frontend/CompilerInstance.h>
#include <clang/Frontend/FrontendActions.h>
#include <clang/Lex/PPCallbacks.h>
#include <clang/Lex/Preprocessor.h>
#include <clang/Lex/PreprocessorOptions.h>
#include <clang/Tooling/Tooling.h>
#include <cstdint>
#include <cstring>
#include <llvm/Support/FileSystem.h>
#include <llvm/Support/MemoryBuffer.h>
#include <memory>
#include <system_error>
#include <type_traits>
#include <utility>
#include <vector>

namespace gentest::codegen {
namespace {
namespace fs = std::filesystem;

// Private, same-executable snapshots. Decomposing each aggregate makes a new
// model field a compile error until both sides of the format account for it.
template <class Archive> bool visit(Archive &archive, BenchmarkOptionsInfo &value) {
    auto &[once, supplied_time, warmup_epochs] = value;
    return archive(once, supplied_time, warmup_epochs);
}

template <class Archive> bool visit(Archive &archive, DeathCallParameters &value) {
    auto &[template_parameters, declarations, template_target, bound_identifiers, parameter_packs] = value;
    return archive(template_parameters, declarations, template_target, bound_identifiers, parameter_packs);
}

template <class Archive> bool visit(Archive &archive, FreeCallArg &value) {
    auto &[kind, fixture_index, value_expression] = value;
    return archive(kind, fixture_index, value_expression);
}

template <class Archive> bool visit(Archive &archive, FreeFixtureUse &value) {
    auto &[type_name, registry_name, scope, suite_name] = value;
    return archive(type_name, registry_name, scope, suite_name);
}

template <class Archive> bool visit(Archive &archive, FixtureDeclInfo &value) {
    auto &[qualified_name, registration_type_name, base_name, namespace_parts, suite_name, scope, tu_filename, filename, line,
           declaration_site_key, entity_key, odr_hash, scan_context, registration_header, scan_slot, importer_reachable] = value;
    return archive(qualified_name, registration_type_name, base_name, namespace_parts, suite_name, scope, tu_filename, filename, line,
                   declaration_site_key, entity_key, odr_hash, scan_context, registration_header, scan_slot, importer_reachable);
}

template <class Archive> bool visit(Archive &archive, TestCaseInfo &value) {
    auto &[qualified_name, display_name, base_name, tu_filename, filename, suite_name, line, linkage, declaration_site_key, entity_key,
           canonical_signature, scan_context, scan_slot, registration_headers, is_benchmark, is_jitter, is_baseline, items_per_call,
           benchmark, is_function_template, returns_value, returns_async, is_death, tags, requirements, should_skip, skip_reason,
           fixture_qualified_name, fixture_lifetime, template_args, call_arguments, overload_pointer_type, overload_needs_object,
           death_parameters, free_fixture_types, free_fixture_entity_keys, free_fixture_emit_types, free_fixture_required_scopes,
           free_fixtures, free_call_args, namespace_parts, inline_namespace_indices, owner] = value;
    return archive(qualified_name, display_name, base_name, tu_filename, filename, suite_name, line, linkage, declaration_site_key,
                   entity_key, canonical_signature, scan_context, scan_slot, registration_headers, is_benchmark, is_jitter, is_baseline,
                   items_per_call, benchmark, is_function_template, returns_value, returns_async, is_death, tags, requirements, should_skip,
                   skip_reason, fixture_qualified_name, fixture_lifetime, template_args, call_arguments, overload_pointer_type,
                   overload_needs_object, death_parameters, free_fixture_types, free_fixture_entity_keys, free_fixture_emit_types,
                   free_fixture_required_scopes, free_fixtures, free_call_args, namespace_parts, inline_namespace_indices, owner);
}

struct Writer {
    std::string bytes;

    template <class... Ts> bool operator()(Ts &...values) { return (field(values) && ...); }

    template <class T> bool field(T &value) {
        if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
            bytes.append(reinterpret_cast<const char *>(&value), sizeof(value));
            return true;
        } else {
            return visit(*this, value);
        }
    }

    bool field(std::string &value) {
        auto size = value.size();
        field(size);
        bytes.append(value);
        return true;
    }

    template <class T> bool field(std::optional<T> &value) {
        bool present = value.has_value();
        return field(present) && (!present || field(*value));
    }

    template <class T> bool field(std::vector<T> &values) {
        auto count = values.size();
        field(count);
        for (auto &value : values)
            field(value);
        return true;
    }

    bool field(std::vector<bool> &values) {
        auto count = values.size();
        field(count);
        for (bool value : values)
            field(value);
        return true;
    }
};

struct Reader {
    llvm::StringRef bytes;

    template <class... Ts> bool operator()(Ts &...values) { return (field(values) && ...); }

    template <class T> bool field(T &value) {
        if constexpr (std::is_integral_v<T> || std::is_enum_v<T>) {
            if (bytes.size() < sizeof(value))
                return false;
            if constexpr (std::is_same_v<T, bool>) {
                if (bytes.front() != 0 && bytes.front() != 1)
                    return false;
                value = bytes.front() != 0;
            } else {
                std::memcpy(&value, bytes.begin(), sizeof(value));
            }
            bytes = bytes.drop_front(sizeof(value));
            return true;
        } else {
            return visit(*this, value);
        }
    }

    bool field(std::string &value) {
        std::size_t size{};
        if (!field(size) || size > bytes.size())
            return false;
        value = bytes.take_front(size).str();
        bytes = bytes.drop_front(size);
        return true;
    }

    template <class T> bool field(std::optional<T> &value) {
        bool present{};
        return field(present) && (!present || field(value.emplace()));
    }

    template <class T> bool field(std::vector<T> &values) {
        std::size_t count{};
        if (!field(count) || count > bytes.size())
            return false;
        for (std::size_t i = 0; i < count; ++i) {
            T item{};
            if (!field(item))
                return false;
            values.push_back(std::move(item));
        }
        return true;
    }
};

using snapshot::append;
using snapshot::digest;

// A depfile alone misses changes such as a new, higher-priority include
// or a previously false __has_include. Replay preprocessing and fingerprint
// the buffers Clang actually reads, including comments and presumed paths.
class Inputs final : public clang::PPCallbacks {
  public:
    Inputs(clang::SourceManager &sources, const ListedInputs &listed_inputs, llvm::SHA256 &key, bool &usable)
        : sources_(sources), listed_inputs_(listed_inputs), key_(key), usable_(usable) {}

    void FileChanged(clang::SourceLocation loc, FileChangeReason reason, clang::SrcMgr::CharacteristicKind kind, clang::FileID) override {
        if (reason != EnterFile || loc.isInvalid())
            return;
        auto id      = sources_.getFileID(loc);
        bool invalid = false;
        auto buffer  = sources_.getBufferData(id, &invalid);
        if (invalid) {
            usable_ = false;
            return;
        }
        append(key_, "file");
        append(key_, std::to_string(kind));
        // A pragma can turn an ordinary include into a system header after entry.
        // Its listed status then determines whether its cases are visible.
        if (listed_inputs_.contains(sources_, loc))
            append(key_, "listed");
        if (auto entry = sources_.getFileEntryRefForID(id)) {
            append(key_, entry->getName());
            append(key_, entry->getFileEntry().tryGetRealPathName());
            // Results identify a declaration by its file. Reusing one after the
            // file was replaced could match an unrelated file with that identity.
            const auto identity = entry->getFileEntry().getUniqueID();
            append(key_, std::to_string(identity.getDevice()));
            append(key_, std::to_string(identity.getFile()));
        }
        append(key_, buffer);
    }

    void HasInclude(clang::SourceLocation, llvm::StringRef name, bool, clang::OptionalFileEntryRef file,
                    clang::SrcMgr::CharacteristicKind) override {
        append(key_, "has-include");
        append(key_, name);
        append(key_, file ? file->getName() : llvm::StringRef{});
    }

    // Embedded resources don't necessarily appear as an entered file.
    void HasEmbed(clang::SourceLocation, llvm::StringRef, bool, clang::OptionalFileEntryRef) override { usable_ = false; }
    void EmbedDirective(clang::SourceLocation, llvm::StringRef, bool, clang::OptionalFileEntryRef,
                        const clang::LexEmbedParametersResult &) override {
        usable_ = false;
    }

    void MacroExpands(const clang::Token &tok, const clang::MacroDefinition &, clang::SourceRange, const clang::MacroArgs *) override {
        const auto *id = tok.getIdentifierInfo();
        if (id && (id->isStr("__TIME__") || id->isStr("__DATE__") || id->isStr("__TIMESTAMP__")))
            usable_ = false;
    }

  private:
    clang::SourceManager &sources_;
    const ListedInputs   &listed_inputs_;
    llvm::SHA256         &key_;
    bool                 &usable_;
};

class Probe final : public clang::PreprocessOnlyAction {
  public:
    Probe(DiscoveryCache &cache, bool fallback) : cache_(cache), fallback_(fallback) {}
    bool PrepareToExecuteAction(clang::CompilerInstance &compiler) override {
        if (fallback_)
            prepare_header_input(compiler);
        return true;
    }
    bool BeginSourceFileAction(clang::CompilerInstance &compiler) override {
        cache_.observe(compiler);
        return true;
    }

  private:
    DiscoveryCache &cache_;
    bool            fallback_;
};

class ProbeFactory final : public clang::tooling::FrontendActionFactory {
  public:
    ProbeFactory(DiscoveryCache &cache, bool fallback) : cache_(cache), fallback_(fallback) {}
    std::unique_ptr<clang::FrontendAction> create() override { return std::make_unique<Probe>(cache_, fallback_); }

  private:
    DiscoveryCache &cache_;
    bool            fallback_;
};
} // namespace

void prepare_header_input(clang::CompilerInstance &compiler) {
    // The borrowed registration command may force source mode (e.g. -TP).
    // This slot is a header: preserve its language and diagnostics, but
    // make #pragma once effective before preprocessing starts.
    for (auto &input : compiler.getFrontendOpts().Inputs) {
        const auto kind = input.getKind().getHeader();
        input           = input.isFile() ? clang::FrontendInputFile{input.getFile(), kind, input.isSystem()}
                                         : clang::FrontendInputFile{input.getBuffer(), kind, input.isSystem()};
    }
    compiler.getLangOpts().IsHeaderFile = true;
}

std::string DiscoveryCache::generator_id(const char *program) {
    static int anchor;
    return snapshot::binary_id(llvm::sys::fs::getMainExecutable(program, &anchor));
}

DiscoveryCache::DiscoveryCache(const CollectorOptions &options, const ListedInputs &listed_inputs, std::string_view generator,
                               std::size_t slot, DiscoveryContext context)
    : registration_(options.module_importer_registration ? options.module_registration_outputs[slot]
                                                         : options.header_registration_outputs[slot]),
      listed_inputs_(&listed_inputs), module_arg_(context.module_arg),
      fallback_(slot < options.scan_slot_kinds.size() && options.scan_slot_kinds[slot] == "fallback-header") {
    path_ = options.tu_output_dir / ".gentest-discovery" / (std::to_string(slot) + ".bin");
    append(key_, generator);
    append(key_, options.module_importer_registration ? "module" : "header");
    append(key_, options.discover_mocks ? "with-mocks" : "tests");
    append(key_, context.fingerprint);
    append(key_, fs::current_path().generic_string());
    append(key_, registration_.generic_string());
    append(key_, clang::getClangFullVersion());
    append(key_, options.sources[slot]);
    append(key_, std::to_string(slot));
    append(key_, fallback_ ? "header" : "source");
    if (slot < options.compile_context_ids.size())
        append(key_, options.compile_context_ids[slot]);
    append(key_, options.strict_fixture ? "strict" : "normal");
    append(key_, options.quiet_clang ? "quiet" : "warnings");
}

void DiscoveryCache::observe(clang::CompilerInstance &compiler) {
    auto       &pp       = compiler.getPreprocessor();
    const auto &frontend = compiler.getFrontendOpts();
    const auto &search   = compiler.getHeaderSearchOpts();
    // A module slot may use exactly the private PCM whose snapshot digest is in the key.
    const auto &modules       = search.PrebuiltModuleFiles;
    const bool  known_modules = module_arg_.empty() ? modules.empty()
                                                    : modules.size() == 1 && modules.begin()->first == "gentest" &&
                                                          module_arg_ == "-fmodule-file=gentest=" + modules.begin()->second;
    usable_ = compiler.getPreprocessorOpts().ImplicitPCHInclude.empty() && search.VFSOverlayFiles.empty() && !search.ImplicitModuleMaps &&
              known_modules && search.PrebuiltModulePaths.empty() && frontend.ModuleMapFiles.empty() && frontend.ModuleFiles.empty() &&
              frontend.Plugins.empty() && frontend.AddPluginActions.empty();
    if (!usable_)
        return;
    auto args = compiler.getInvocation().getCC1CommandLine();
    // Ninja adds the BMI destination after the first build. Syntax-only
    // discovery never writes it, even when Clang supplies a default path.
    if (!module_arg_.empty())
        std::erase_if(args, [](const auto &arg) { return arg.starts_with("-fmodule-output="); });
    append(key_, std::to_string(args.size()));
    for (const auto &arg : args) {
        if (arg == "-fmodules") {
            usable_ = false;
            return;
        }
        // Only the validated PCM's private path changes on every run.
        if (!module_arg_.empty() && arg == module_arg_)
            append(key_, "-fmodule-file=gentest=<snapshot>");
        else
            append(key_, arg);
    }
    append(key_, pp.getPredefines());
    pp.addPPCallbacks(std::make_unique<Inputs>(compiler.getSourceManager(), *listed_inputs_, key_, usable_));
}

bool DiscoveryCache::load(clang::tooling::ClangTool &tool, Discovery &out) const {
    // A clean build must rediscover every input, even if a private snapshot survived.
    std::error_code ec;
    if (!fs::is_regular_file(registration_, ec))
        return false;
    auto file = llvm::MemoryBuffer::getFile(path_.string(), false, false);
    if (!file || (*file)->getBufferSize() < 32)
        return false;
    auto                      probe = *this;
    ProbeFactory              factory(probe, fallback_);
    clang::DiagnosticConsumer diagnostics;
    tool.setDiagnosticConsumer(&diagnostics);
    tool.setPrintErrorMessage(false);
    const int status = tool.run(&factory);
    tool.setPrintErrorMessage(true);
    tool.setDiagnosticConsumer(nullptr);
    if (status != 0 || diagnostics.getNumErrors() != 0 || diagnostics.getNumWarnings() != 0 || !probe.usable_)
        return false;
    auto   bytes = (*file)->getBuffer();
    Reader reader{bytes.drop_front(32)};
    if (bytes.take_front(32) != digest(probe.key_, reader.bytes))
        return false;
    Discovery result;
    if (!reader(result.cases, result.fixtures, result.dependencies) || !reader.bytes.empty())
        return false;
    out = std::move(result);
    return true;
}

void DiscoveryCache::store(Discovery &result) const {
    if (!usable_)
        return;
    Writer writer;
    writer(result.cases, result.fixtures, result.dependencies);

    snapshot::write_snapshot(path_, key_, writer.bytes);
}
} // namespace gentest::codegen
