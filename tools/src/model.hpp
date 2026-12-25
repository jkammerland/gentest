// Shared model types for gentest codegen
//
// These types are passed among discovery, validation, emission and tooling
// components to describe parsed attributes and tests.
#pragma once

#include <compare>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gentest::codegen {

enum class FixtureLifetime {
    None,
    MemberEphemeral,
    MemberSuite,
    MemberGlobal,
};

enum class FixtureScope {
    Local,
    Suite,
    Global,
};

enum class MockBackend {
    Gentest,
    GMock,
    Trompeloeil,
};

enum class TemplateParamKind {
    Type,
    Value,
    Template,
};

struct TemplateParamInfo {
    TemplateParamKind kind = TemplateParamKind::Type;
    std::string       name;
    bool              is_pack = false;
    // Spelling used when referencing the parameter inside a dependent
    // template-id, for example "T" or "Ts...".
    std::string usage_spelling;
    // A class type that a string literal converts to, such as a fixed string.
    bool takes_string_literal = false;
};

struct TemplateBindingSet {
    std::string param_name;
    // Raw candidate bindings as written in the attribute after the parameter
    // name. For packs, each candidate is expected to be a parenthesized row.
    std::vector<std::string> candidates;
    // The spelling of each candidate that is a string literal; empty for others.
    std::vector<std::string> literals;
};

struct FreeFixtureUse {
    std::string  type_name;     // importer-visible C++ spelling (fully qualified, no leading ::)
    std::string  registry_name; // canonical runtime identity; empty means type_name
    FixtureScope scope = FixtureScope::Local;
    std::string  suite_name; // only for suite fixtures

    auto operator<=>(const FreeFixtureUse &) const = default;
};

enum class FreeCallArgKind {
    Fixture,
    Value,
};

struct FreeCallArg {
    FreeCallArgKind kind = FreeCallArgKind::Fixture;
    // Index into TestCaseInfo::free_fixtures when kind == Fixture.
    std::size_t fixture_index = 0;
    // C++ expression string when kind == Value.
    std::string value_expression;

    auto operator<=>(const FreeCallArg &) const = default;
};

struct FixtureDeclInfo {
    std::string qualified_name;
    // Importer-visible C++ spelling used to instantiate shared fixture support.
    // This may be an exported alias for a module-private qualified_name.
    std::string              registration_type_name;
    std::string              base_name;
    std::vector<std::string> namespace_parts;
    std::string              suite_name;
    FixtureScope             scope = FixtureScope::Local;
    std::string              tu_filename;
    std::string              filename;
    unsigned                 line = 0;
    // Internal identities for deterministic header-declaration merging.
    std::string declaration_site_key;
    std::string entity_key;
    unsigned    odr_hash = 0;
    std::string scan_context;
    // Header paired with the selected owning scan context. `filename` may be
    // replaced by the canonical metadata site during serial merge.
    std::string registration_header;
    std::size_t scan_slot          = 0;
    bool        importer_reachable = true;
};

// Parsed attribute name with its argument strings as written in source.
struct ParsedAttribute {
    std::string              name;
    std::vector<std::string> arguments;
    // Preserve spelling for attributes whose grammar distinguishes strings from integers.
    std::vector<std::string> argument_tokens;
    // The spelling with macro names where argument_tokens has their expansion.
    // Empty when both are the same or their arguments do not correspond.
    std::vector<std::string> named_tokens;
};

struct BenchmarkOptionsInfo {
    bool                         once          = false;
    bool                         supplied_time = false;
    std::optional<std::uint64_t> warmup_epochs;
};

// Gathered attributes split by namespace context for a declaration.
// `gentest` are the ones we validate strictly; `other_namespaces` are just
// names preserved to report an informational warning.
struct AttributeCollection {
    std::vector<ParsedAttribute> gentest;
    std::vector<std::string>     other_namespaces;
    std::vector<std::string>     mis_scoped_gentest;
};

// Options consumed by the generator tool entry point.
// - sources: translation units to scan
// - clang_args: extra arguments appended to the underlying clang invocation
// - compilation_database: directory containing compile_commands.json
// - check_only: validate without emitting any output
struct CollectorOptions {
    std::filesystem::path tu_output_dir;
    // Optional explicit per-source TU registration headers. When provided in
    // TU mode, this must stay aligned with `sources` and overrides the legacy
    // `<tu_output_dir>/<source>.h` derivation.
    std::vector<std::filesystem::path> tu_output_headers;
    // Build-owned per-source module wrapper outputs. In TU mode this stays
    // aligned with `sources`; any discovered named module source requires a
    // non-empty explicit slot instead of tool-side filename derivation.
    std::vector<std::filesystem::path> module_wrapper_outputs;
    // Build-owned per-source importer registration outputs. This mode stays
    // aligned with `sources` and is validated by gentest_codegen after it has
    // classified each module source.
    std::vector<std::filesystem::path> module_registration_outputs;
    // Build-owned per-source additive registration sources. These sources
    // include annotated headers and are appended to the target; they never
    // include an authored implementation source.
    std::vector<std::filesystem::path> header_registration_outputs;
    // Internal scan-slot plan aligned with `sources`: "authored-tu" or
    // "fallback-header". Empty preserves the legacy all-authored behavior.
    std::vector<std::string> scan_slot_kinds;
    std::vector<std::string> compile_context_ids;
    // Normalized semantic compile-context fingerprints computed from the
    // target-unique generated slot commands and verified after retargeting the
    // same commands to their authored scan inputs.
    std::vector<std::string> compile_context_fingerprints;
    std::filesystem::path    artifact_manifest_path;
    bool                     prune_registrations = false;
    // Build-owned per-domain mock outputs. When mock outputs are requested,
    // these must stay aligned with the ordered mock domain plan: header first,
    // then the first-seen unique named modules in source order.
    std::vector<std::filesystem::path>                                  mock_domain_registry_outputs;
    std::vector<std::filesystem::path>                                  mock_domain_impl_outputs;
    std::vector<std::string>                                            mock_output_domain_modules;
    std::filesystem::path                                               mock_manifest_output_path;
    std::filesystem::path                                               mock_manifest_input_path;
    std::filesystem::path                                               mock_registration_manifest_path;
    std::filesystem::path                                               mock_registry_path;
    std::filesystem::path                                               mock_impl_path;
    std::filesystem::path                                               mock_public_header_path;
    std::filesystem::path                                               mock_aggregate_module_path;
    std::string                                                         mock_aggregate_module_name;
    std::optional<std::filesystem::path>                                depfile_path;
    std::vector<std::string>                                            sources;
    std::unordered_map<std::string, std::string>                        module_interface_names_by_source;
    std::unordered_set<std::string>                                     module_interface_sources;
    std::unordered_map<std::string, std::vector<std::filesystem::path>> explicit_module_sources_by_name;
    std::vector<std::string>                                            clang_args;
    std::optional<std::filesystem::path>                                compilation_database;
    bool                                                                shared_registration = false;
    std::string                                                         cmake_module_map;
    std::optional<std::filesystem::path>                                module_provider_compdb;
    std::optional<std::filesystem::path>                                source_root;
    MockBackend                                                         mock_backend = MockBackend::Gentest;
    std::optional<std::filesystem::path>                                clang_scan_deps_executable;
    // Public include roots of an explicit mock target. When set, generated
    // mock headers spell each mocked type's definition header relative to the
    // closest containing root, so the include stays valid after installation.
    std::vector<std::filesystem::path> mock_include_roots;
    // Maximum parallelism used when parsing/emitting multiple inputs.
    // 0 selects std::thread::hardware_concurrency().
    std::size_t jobs                            = 0;
    bool        discover_mocks                  = false;
    bool        strict_fixture                  = false;
    bool        quiet_clang                     = false;
    bool        reuse_modules                   = false;
    bool        incremental                     = false;
    bool        check_only                      = false;
    bool        header_declaration_registration = false;
    bool        module_importer_registration    = false;
};

// Signature of the generated call that finishes argument conversion before a death body starts.
struct DeathCallParameters {
    std::string              template_parameters;
    std::string              declarations;
    std::string              template_target;
    std::vector<std::string> bound_identifiers;
    std::vector<bool>        parameter_packs;
};

// Description of a discovered test function or member function.
// - qualified_name: fully qualified symbol name used to call the test
// - display_name: display string exposed to users (from test("...") and suite prefix)
// - suite_name: logical suite (the enclosing namespace path, joined with '/')
// - filename/line: origin information for list/diagnostics
// - tags/requirements/skip/skip_reason/owner: validation results
// - fixture_*: present for member tests; empty for free functions
struct TestCaseInfo {
    std::string qualified_name;
    std::string display_name;
    // Base name (suite/name) used for uniqueness checks across translation units.
    std::string base_name;
    // Translation unit (main file) that produced this case (used for TU-mode grouping).
    std::string tu_filename;
    std::string filename;
    std::string suite_name;
    unsigned    line    = 0;
    unsigned    linkage = 0;
    // Internal identities for deterministic header-declaration merging.
    std::string declaration_site_key;
    std::string entity_key;
    std::string canonical_signature;
    std::string scan_context;
    std::size_t scan_slot = 0;
    // Authored headers that must be included under the selected occurrence's
    // compile context. The declaration header is added during serial merge;
    // shared-fixture headers are recorded during fixture resolution.
    std::vector<std::string> registration_headers;
    // Benchmarks: true if discovered via bench("...") attribute
    bool                 is_benchmark   = false;
    bool                 is_jitter      = false;
    bool                 is_baseline    = false;
    std::uint64_t        items_per_call = 1;
    BenchmarkOptionsInfo benchmark;
    // True when the discovered callable is declared as a function template.
    bool is_function_template = false;
    // True when the test function/method returns a non-void value.
    bool returns_value = false;
    // True when the discovered callable returns gentest::awaitable<T>.
    bool returns_async = false;
    // Tags and metadata
    bool                     is_death{false};
    std::vector<std::string> tags;
    std::vector<std::string> requirements;
    bool                     should_skip = false;
    std::string              skip_reason;
    // Fixture/method support.
    // This is populated for member tests. Free-function shared fixture parameters stay in free_fixtures; rendering may still publish the
    // first shared free fixture as the generated Case.fixture so runner ordering can respect shared fixture boundaries.
    std::string     fixture_qualified_name;
    FixtureLifetime fixture_lifetime = FixtureLifetime::None;
    // Template instantiation info (for display and call generation)
    std::vector<std::string> template_args;
    // Call-time arguments for free/member tests (e.g., parameterized value list joined by ',').
    std::string         call_arguments;
    std::string         overload_pointer_type;
    bool                overload_needs_object = false;
    DeathCallParameters death_parameters;
    // Free-function fixtures inferred from function signature parameter types.
    // Raw fixture type tokens as discovered from the signature; resolved after discovery.
    std::vector<std::string> free_fixture_types;
    // Stable canonical declaration identity for each inferred fixture type.
    // Used to resolve the same shared fixture across module-primary scan slots.
    std::vector<std::string> free_fixture_entity_keys;
    // Source-level spellings used when a fixture resolves as local. These may differ from
    // free_fixture_types for exported aliases whose canonical type is module-private.
    std::vector<std::string> free_fixture_emit_types;
    // Optional expected scope for each inferred fixture type (same length/order as free_fixture_types).
    // Set when the referenced type declaration is explicitly marked fixture(suite/global).
    std::vector<std::optional<FixtureScope>> free_fixture_required_scopes;
    // Resolved fixture uses with scope/suite metadata.
    std::vector<FreeFixtureUse> free_fixtures;
    // Ordered free-function call argument bindings (supports fixture/value interleaving).
    std::vector<FreeCallArg> free_call_args;
    // Namespace parts for this test (used for fixture resolution).
    std::vector<std::string> namespace_parts;
    std::vector<std::size_t> inline_namespace_indices;
    // Declared owner metadata, independent of user-defined tags.
    std::string owner;
};

// Parameter metadata for mocked member functions.
struct MockParamInfo {
    // Spelling used verbatim in generated signatures. Every namespace-scope name
    // is globally qualified (`::ns::T`), because mocks are emitted inside
    // namespace gentest; template parameter names stay unqualified.
    std::string type;
    std::string name; // argument name (auto-assigned when empty)
    // Full parameter declaration without the default argument, with `name`
    // placed inside the declarator (`void (*cb)(int)`, `int (&values)[2]`).
    // Renderers fall back to `type name` when empty.
    std::string declaration;
    std::string default_arg;
    enum class PassStyle {
        Value,
        LValueRef,
        RValueRef,
        ForwardingRef,
    };
    PassStyle pass_style = PassStyle::Value;
};

enum class MockMethodCvQualifier {
    None,
    Const,
    Volatile,
    ConstVolatile,
};

enum class MockMethodRefQualifier {
    None,
    LValue,
    RValue,
};

struct MockMethodQualifiers {
    MockMethodCvQualifier  cv          = MockMethodCvQualifier::None;
    MockMethodRefQualifier ref         = MockMethodRefQualifier::None;
    bool                   is_noexcept = false;
};

// Parameter metadata for mocked constructors.
struct MockCtorInfo {
    std::vector<MockParamInfo>     parameters;
    std::string                    template_prefix; // e.g. "template <typename T, int N>"
    std::vector<TemplateParamInfo> template_params;
    bool                           is_explicit = false;
    bool                           is_noexcept = false;
};

// One declaration that a call to a mocked method reaches: the method itself, or
// a virtual method of a base class that the mock overrides with it.
struct MockMethodDeclarationInfo {
    // Globally qualified (`::ns::Base`). Empty when generated code cannot name
    // the class; the method is then selected through the target.
    std::string declaring_class;
    std::string return_type;
    bool        is_protected = false;
    bool        is_noexcept  = false;
};

// Discovered member function suitable for mocking.
//
// `return_type` is globally qualified like MockParamInfo::type. Pointers and
// references to functions or arrays (and member-function pointers) are spelled
// as `::std::type_identity_t<...>`, so the type can precede a function name
// and compose into `R(Args)` and `R (C::*)(Args)`.
struct MockMethodInfo {
    std::string                    qualified_name; // e.g. Namespace::Type::method
    std::string                    method_name;    // unqualified method identifier
    std::string                    return_type;    // see comment above
    std::vector<MockParamInfo>     parameters;
    std::string                    template_prefix; // e.g. "template <typename T, int N>"
    std::vector<TemplateParamInfo> template_params;
    bool                           is_protected           = false;
    bool                           is_static              = false;
    bool                           is_virtual             = false;
    bool                           is_pure_virtual        = false;
    bool                           is_final               = false;
    bool                           is_variadic            = false;
    bool                           is_overloaded_operator = false;
    bool                           is_conversion_operator = false;
    // A member template has constraints that `template_prefix` does not repeat.
    bool is_constrained = false;
    // Lookup of the name in the target is ambiguous, as when two bases declare it.
    bool                 has_ambiguous_name = false;
    MockMethodQualifiers qualifiers;
    // The captured declaration first, then the base declarations it stands for.
    // Their return types and exception specifications may differ from the mock's.
    std::vector<MockMethodDeclarationInfo> declarations;
};

struct MockNamespaceScopeInfo {
    std::string name;
    bool        is_inline           = false;
    bool        is_exported         = false;
    std::size_t lexical_close_group = 0;
    std::string reopen_prefix;
};

// Mockable class/struct description gathered from AST.
struct MockClassInfo {
    enum class DefinitionKind {
        HeaderLike,
        NamedModule,
    };

    std::string qualified_name;
    std::string display_name; // pretty name for diagnostics/codegen
    // Absolute (or normalized) path to the file that contains the target type
    // definition used for registry include generation.
    std::string    definition_file;
    DefinitionKind definition_kind = DefinitionKind::HeaderLike;
    // Source files that instantiate gentest::mock<T> for this target.
    std::vector<std::string> use_files;
    // Owning named module for module-defined mocks. Empty for header-like definitions.
    std::string definition_module_name;
    // Non-empty when the target type is nested in another record type.
    std::string enclosing_record_scope;
    bool        is_template_specialization = false;
    // Global-scope insertion point within `definition_file` where module-owned
    // mock attachments can be injected safely.
    std::optional<std::size_t> attachment_insertion_offset;
    // Lexical namespace chain enclosing the injected attachment point. When
    // non-empty, emitters close these scopes, inject the specialization at
    // global scope, then reopen them before resuming the source text.
    std::vector<MockNamespaceScopeInfo> attachment_namespace_chain;
    bool                                derive_for_virtual          = false;
    bool                                has_accessible_default_ctor = false;
    bool                                has_virtual_destructor      = false;
    std::vector<std::string>            unhidden_method_names;
    std::vector<MockCtorInfo>           constructors;
    // The target has public constructors that the mock does not declare: ones
    // that the target inherits, and ones that the mock can only inherit.
    bool                        inherits_constructors = false;
    std::vector<MockMethodInfo> methods;
    // Methods that the target declares final, which the mock cannot override.
    std::vector<MockMethodInfo> final_methods;
};

} // namespace gentest::codegen
