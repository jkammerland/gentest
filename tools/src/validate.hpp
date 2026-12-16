// Validation of gentest attributes into summaries used by generator and tools.
#pragma once

#include "model.hpp"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace gentest::codegen {

// Summary of function-level attributes after validation.
// - case_name: optional display base name override (from test("...")/bench("...")/jitter("..."))
// - tags/requirements/owner: collected metadata
// - should_skip/skip_reason: skip semantics
// - had_error: any validation error encountered (diagnosed via `report`)
struct AttributeSummary {
    bool                       is_case = false;
    std::optional<std::string> case_name;
    bool                       is_death{false};
    std::vector<std::string>   tags;
    std::vector<std::string>   requirements;
    bool                       should_skip = false;
    std::string                skip_reason;
    bool                       had_error      = false;
    bool                       is_benchmark   = false;
    bool                       is_jitter      = false;
    bool                       is_baseline    = false;
    std::uint64_t              items_per_call = 1;
    BenchmarkOptionsInfo       benchmark;
    // Template matrix: one candidate list per declared template parameter.
    std::vector<TemplateBindingSet> template_sets;
    // Parameterized tests: named parameters with literal values.
    struct ParamSet {
        std::string              param_name; // function parameter name
        std::vector<std::string> values;     // expression tokens
    };
    std::vector<ParamSet> parameter_sets;
    // Parameter generators
    struct RangeSpec {
        std::string name;
        std::string start;
        std::string step;
        std::string end;
    };
    struct LinspaceSpec {
        std::string name;
        std::string start;
        std::string end;
        std::string count;
    };
    struct GeomSpec {
        std::string name;
        std::string start;
        std::string factor;
        std::string count;
    };
    struct LogspaceSpec {
        std::string name;
        std::string start_exp;
        std::string end_exp;
        std::string count;
        std::string base;
    };
    std::vector<RangeSpec>    parameter_ranges;
    std::vector<LinspaceSpec> parameter_linspaces;
    std::vector<GeomSpec>     parameter_geoms;
    std::vector<LogspaceSpec> parameter_logspaces;
    // Parameter rows: bundle multiple arguments per test row to avoid Cartesian products.
    struct ParamPack {
        struct Row {
            std::string              id;
            std::vector<std::string> values;
        };
        std::string              attribute;
        std::vector<std::string> names; // function parameter names, in order
        std::vector<Row>         rows;
    };
    std::vector<ParamPack>     param_packs;
    std::optional<std::string> owner;
};

// Summary of class/struct-level attributes after validation.
// - lifetime: whether the fixture instance is ephemeral, shared per-suite, or global
// - had_error: any validation error encountered (diagnosed via `report`)
struct FixtureAttributeSummary {
    bool            had_error = false;
    FixtureLifetime lifetime  = FixtureLifetime::MemberEphemeral;
};

// Summary of namespace-level attributes after validation. gentest defines no
// namespace attributes, so every gentest attribute on a namespace is an error.
struct NamespaceAttributeSummary {
    bool had_error = false;
};

// Validate a parsed `gentest::` attribute list (function scope) and collect
// metadata.
// Args:
//  - parsed: output of parse_attribute_list
//  - report: callback for each diagnostic message
// Returns: AttributeSummary populated with validated information.
auto validate_attributes(const std::vector<ParsedAttribute> &parsed, const std::function<void(const std::string &)> &report)
    -> AttributeSummary;

// Validate class/struct-level attributes applicable to fixtures.
// Recognized: stateful_fixture (flag). Unknown gentest:: attributes at class
// scope are hard errors; other namespaces are reported by discovery.
// Args/returns: like validate_attributes, but returning fixture semantics only.
auto validate_fixture_attributes(const std::vector<ParsedAttribute> &parsed, const std::function<void(const std::string &)> &report)
    -> FixtureAttributeSummary;

// Validate the gentest attributes written on a namespace. None is accepted:
// 'suite' reports that it was removed in gentest 2.0.0 (once per list), and
// any other name is unknown. Other attribute namespaces are reported by
// discovery.
auto validate_namespace_attributes(const std::vector<ParsedAttribute> &parsed, const std::function<void(const std::string &)> &report)
    -> NamespaceAttributeSummary;

} // namespace gentest::codegen
