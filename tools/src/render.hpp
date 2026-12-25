// Rendering helpers for template partials used by the emitter.
#pragma once

#include "model.hpp"

#include <cstddef>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::codegen::render {

// Forward decls for free functions
// Render forward declarations for free functions (non-member tests).
// Args come from discovery; `tpl_line`/`tpl_ns` are partial templates.
std::string_view render_forward_decls(const std::vector<TestCaseInfo> &cases, const std::string &tpl_line, const std::string &tpl_ns);

struct TraitArrays {
    std::string              declarations;
    std::vector<std::string> tag_names;
    std::vector<std::string> req_names;
};

struct WrapperTemplates {
    const std::string &free_test;
    const std::string &free;
    const std::string &free_fixtures;
    const std::string &free_fixtures_measured;
    const std::string &ephemeral;
    const std::string &stateful;
};

// Render constexpr string_view arrays for tags and requirements for each case.
TraitArrays render_trait_arrays(const std::vector<TestCaseInfo> &cases, const std::string &tpl_array_empty,
                                const std::string &tpl_array_nonempty);

// Render per-test invocation wrappers for free/member tests.
std::string render_wrappers(const std::vector<TestCaseInfo> &cases, const WrapperTemplates &templates);

// Render kCases initializer entries for cases [first, last) from discovered tests and trait arrays.
std::string render_case_entries(const std::vector<TestCaseInfo> &cases, const std::vector<std::string> &tag_names,
                                const std::vector<std::string> &req_names, const std::string &tpl_case_entry, std::size_t first = 0,
                                std::size_t last = static_cast<std::size_t>(-1));

// Render fixture registration statements for suite/global fixtures.
std::string render_fixture_registrations(const std::vector<FixtureDeclInfo> &fixtures);

// Utility for escaping string literals in generated C++.
std::string escape_string(std::string_view value, bool ascii_only = false);

} // namespace gentest::codegen::render
