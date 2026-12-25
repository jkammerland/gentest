#include "discovery_utils.hpp"

#include <iostream>
#include <string>
#include <string_view>
#include <vector>

using gentest::codegen::TemplateBindingSet;
using gentest::codegen::TemplateParamInfo;
using gentest::codegen::TemplateParamKind;
using gentest::codegen::disc::build_binding_rows;
using gentest::codegen::disc::build_binding_rows_attr_order;
using gentest::codegen::disc::build_template_arg_combos;
using gentest::codegen::disc::build_template_arg_combos_attr_order;
using gentest::codegen::disc::flatten_row_cartesian;
using gentest::codegen::disc::is_parenthesized_row;
using gentest::codegen::disc::parse_parenthesized_row;
using gentest::codegen::disc::trim_ascii_copy;
using gentest::codegen::disc::validate_template_attributes;
using gentest::codegen::disc::validate_template_binding_shape;

namespace {

struct Run {
    int  failures = 0;
    void expect(bool ok, std::string_view msg) {
        if (!ok) {
            ++failures;
            std::cerr << "FAIL: " << msg << "\n";
        }
    }
    void contains(std::string_view haystack, std::string_view needle, std::string_view msg) {
        expect(haystack.find(needle) != std::string_view::npos, msg);
    }
    auto expect_size_at_least(std::size_t actual, std::size_t expected, std::string_view msg) -> bool {
        const bool ok = actual >= expected;
        expect(ok, msg);
        return ok;
    }
    template <typename T> auto expect_non_empty(const T &values, std::string_view msg) -> bool {
        const bool ok = !values.empty();
        expect(ok, msg);
        return ok;
    }
};

auto make_param(TemplateParamKind kind, std::string name, bool is_pack = false, std::string usage = {}) -> TemplateParamInfo {
    TemplateParamInfo info{};
    info.kind           = kind;
    info.name           = std::move(name);
    info.is_pack        = is_pack;
    info.usage_spelling = usage.empty() ? info.name + (is_pack ? "..." : "") : std::move(usage);
    return info;
}

auto make_set(std::string name, std::vector<std::string> candidates) -> TemplateBindingSet {
    TemplateBindingSet set{};
    set.param_name = std::move(name);
    set.candidates = std::move(candidates);
    return set;
}

} // namespace

int main() {
    Run t;

    t.expect(trim_ascii_copy("  abc\t") == "abc", "trim_ascii_copy trims outer whitespace");
    t.expect(trim_ascii_copy(" \t ") == "", "trim_ascii_copy can return empty");

    {
        const auto parsed = parse_parenthesized_row(" ( left, std::pair<int, int> ) ");
        t.expect(parsed.parts.size() == 2, "parse_parenthesized_row splits enclosed row");
        if (t.expect_size_at_least(parsed.parts.size(), 2, "parse_parenthesized_row exposes enclosed row items")) {
            t.expect(parsed.parts[1] == "std::pair<int, int>", "parse_parenthesized_row keeps template commas");
        }
        t.expect(!parsed.had_empty_item, "parse_parenthesized_row reports no empty item");
    }
    {
        const auto parsed = parse_parenthesized_row(" (value,,tail) ");
        t.expect(parsed.had_empty_item, "parse_parenthesized_row reports empty row entry");
        t.expect(parsed.parts.size() == 2, "parse_parenthesized_row keeps non-empty entries");
    }
    {
        const auto parsed = parse_parenthesized_row("not-a-row");
        t.expect(parsed.parts.size() == 1 && parsed.parts[0] == "not-a-row", "parse_parenthesized_row falls back for plain token");
        t.expect(is_parenthesized_row("(a, b)"), "is_parenthesized_row accepts wrapped row");
        t.expect(!is_parenthesized_row(" a, b "), "is_parenthesized_row rejects plain token");
    }

    {
        std::vector<std::string> diags;
        t.expect(validate_template_binding_shape(make_set("Ts", {"(int, double)", "(char)"}),
                                                 make_param(TemplateParamKind::Type, "Ts", true),
                                                 [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_binding_shape accepts pack rows");
        t.expect(diags.empty(), "validate_template_binding_shape pack success has no diagnostics");
    }
    {
        std::vector<std::string> diags;
        t.expect(!validate_template_binding_shape(make_set("Ts", {"int"}), make_param(TemplateParamKind::Type, "Ts", true),
                                                  [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_binding_shape rejects bare pack element");
        if (t.expect_non_empty(diags, "validate_template_binding_shape emits pack-shape diagnostic")) {
            t.contains(diags.front(), "requires parenthesized rows", "validate_template_binding_shape reports pack shape");
        }
    }
    {
        std::vector<std::string> diags;
        t.expect(validate_template_binding_shape(make_set("N", {"(1 + 2)"}), make_param(TemplateParamKind::Value, "N"),
                                                 [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_binding_shape accepts parenthesized value row");
        t.expect(diags.empty(), "validate_template_binding_shape value row has no diagnostics");
    }
    {
        std::vector<std::string> diags;
        t.expect(!validate_template_binding_shape(make_set("T", {"(int)"}), make_param(TemplateParamKind::Type, "T"),
                                                  [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_binding_shape rejects parenthesized non-pack type row");
        if (t.expect_non_empty(diags, "validate_template_binding_shape emits non-pack row diagnostic")) {
            t.contains(diags.front(), "does not accept parenthesized rows", "validate_template_binding_shape reports non-pack row");
        }
    }
    {
        std::vector<std::string> diags;
        t.expect(!validate_template_binding_shape(make_set("Ts", {"(int,,double)"}), make_param(TemplateParamKind::Type, "Ts", true),
                                                  [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_binding_shape rejects empty pack row entry");
        if (t.expect_non_empty(diags, "validate_template_binding_shape emits empty-pack-row diagnostic")) {
            t.contains(diags.front(), "does not accept empty row entries", "validate_template_binding_shape reports empty pack row");
        }
    }

    {
        const auto rows = build_binding_rows(make_set("Ts", {"(int, double)", "(char)"}), make_param(TemplateParamKind::Type, "Ts", true));
        t.expect(rows.size() == 2, "build_binding_rows creates pack rows");
        if (t.expect_size_at_least(rows.size(), 1, "build_binding_rows exposes first pack row")) {
            t.expect(rows[0].size() == 2 && rows[0][1] == "double", "build_binding_rows parses pack row values");
        }
    }
    {
        const auto rows = build_binding_rows(make_set("T", {" int ", " long "}), make_param(TemplateParamKind::Type, "T"));
        t.expect(rows.size() == 2, "build_binding_rows creates scalar rows");
        if (t.expect_size_at_least(rows.size(), 1, "build_binding_rows exposes first scalar row")) {
            t.expect(rows[0].size() == 1 && rows[0][0] == "int", "build_binding_rows trims scalar values");
        }
    }
    {
        auto set     = make_set("Text", {"abc", "Fixed(1)"});
        set.literals = {R"("abc")", ""};
        auto param   = make_param(TemplateParamKind::Value, "Text");
        t.expect(build_binding_rows(set, param) == std::vector<std::vector<std::string>>{{"abc"}, {"Fixed(1)"}},
                 "build_binding_rows uses the text in the quotes for other parameters");
        param.takes_string_literal = true;
        t.expect(build_binding_rows(set, param) == std::vector<std::vector<std::string>>{{R"("abc")"}, {"Fixed(1)"}},
                 "build_binding_rows keeps the literal for a string parameter");
    }
    {
        const auto set   = make_set("Ts", {R"((int, "std::map<int, long>"))", R"_((R"(raw)"))_"});
        auto       param = make_param(TemplateParamKind::Type, "Ts", true);
        t.expect(build_binding_rows(set, param) == std::vector<std::vector<std::string>>{{"int", "std::map<int, long>"}, {R"_(R"(raw)")_"}},
                 "build_binding_rows uses the text in the quotes in a pack row");
        param.takes_string_literal = true;
        t.expect(build_binding_rows(set, param) ==
                     std::vector<std::vector<std::string>>{{"int", R"("std::map<int, long>")"}, {R"_(R"(raw)")_"}},
                 "build_binding_rows keeps the literals in a row for a string pack");
    }
    {
        const auto rows = build_binding_rows_attr_order(make_set("Attr", {"(int, double)", " value "}));
        t.expect(rows.size() == 2, "build_binding_rows_attr_order keeps row count");
        if (t.expect_size_at_least(rows.size(), 2, "build_binding_rows_attr_order exposes both rows")) {
            t.expect(rows[0].size() == 2, "build_binding_rows_attr_order parses parenthesized row");
            t.expect(rows[1].size() == 1 && rows[1][0] == "value", "build_binding_rows_attr_order trims scalar row");
        }
    }

    {
        const auto flattened = flatten_row_cartesian({});
        t.expect(flattened.size() == 1 && flattened[0].empty(), "flatten_row_cartesian returns identity row for empty axes");
    }
    {
        const std::vector<std::vector<std::vector<std::string>>> axes      = {{{"A"}, {"B"}}, {{"1", "2"}, {"3"}}};
        const auto                                               flattened = flatten_row_cartesian(axes);
        t.expect(flattened.size() == 4, "flatten_row_cartesian computes Cartesian product");
        t.expect(flattened[0].size() == 3, "flatten_row_cartesian concatenates row payloads");
        t.expect(flattened[3][0] == "B" && flattened[3][1] == "3", "flatten_row_cartesian preserves axis order");
    }
    {
        std::vector<std::string>              diags;
        const std::vector<TemplateBindingSet> sets = {
            make_set("T", {"int", "long"}),
            make_set("Ts", {"(char)", "(short, unsigned)"}),
        };
        const std::vector<TemplateParamInfo> params = {
            make_param(TemplateParamKind::Type, "T"),
            make_param(TemplateParamKind::Type, "Ts", true),
        };
        t.expect(validate_template_attributes(sets, params, [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_attributes accepts matching sets");
        t.expect(diags.empty(), "validate_template_attributes success has no diagnostics");
    }
    {
        std::vector<std::string>              diags;
        const std::vector<TemplateBindingSet> sets  = {make_set("T", {"int"})};
        const std::vector<TemplateParamInfo> params = {make_param(TemplateParamKind::Type, "T"), make_param(TemplateParamKind::Value, "N")};
        t.expect(!validate_template_attributes(sets, params, [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_attributes rejects missing param set");
        if (t.expect_non_empty(diags, "validate_template_attributes emits missing-set diagnostic")) {
            t.contains(diags.front(), "missing 'template(N, ...)'", "validate_template_attributes reports missing set");
        }
    }
    {
        std::vector<std::string>              diags;
        const std::vector<TemplateBindingSet> sets   = {make_set("T", {"int"}), make_set("Ghost", {"double"})};
        const std::vector<TemplateParamInfo>  params = {make_param(TemplateParamKind::Type, "T")};
        t.expect(!validate_template_attributes(sets, params, [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_attributes rejects unknown param set");
        if (t.expect_non_empty(diags, "validate_template_attributes emits unknown-set diagnostic")) {
            t.contains(diags.front(), "unknown template parameter 'Ghost'", "validate_template_attributes reports unknown set");
        }
    }
    {
        std::vector<std::string>              diags;
        const std::vector<TemplateBindingSet> sets   = {make_set("Ts", {"int"})};
        const std::vector<TemplateParamInfo>  params = {make_param(TemplateParamKind::Type, "Ts", true)};
        t.expect(!validate_template_attributes(sets, params, [&](const std::string &m) { diags.push_back(m); }),
                 "validate_template_attributes propagates shape failure");
        if (t.expect_non_empty(diags, "validate_template_attributes emits shape-failure diagnostic")) {
            t.contains(diags.front(), "requires parenthesized rows", "validate_template_attributes reports shape failure");
        }
    }

    {
        const std::vector<TemplateBindingSet> sets = {
            make_set("T", {"int", "long"}),
            make_set("Ts", {"(char)", "(short, unsigned)"}),
        };
        const std::vector<TemplateParamInfo> params = {
            make_param(TemplateParamKind::Type, "T"),
            make_param(TemplateParamKind::Type, "Ts", true),
        };
        const auto combos = build_template_arg_combos(sets, params);
        t.expect(combos.size() == 4, "build_template_arg_combos expands declaration-order Cartesian product");
        if (t.expect_size_at_least(combos.size(), 4, "build_template_arg_combos exposes expected combinations")) {
            t.expect(combos[0].size() == 2 && combos[0][0] == "int" && combos[0][1] == "char",
                     "build_template_arg_combos preserves declaration order");
            t.expect(combos[3].size() == 3 && combos[3][0] == "long" && combos[3][1] == "short" && combos[3][2] == "unsigned",
                     "build_template_arg_combos flattens pack rows");
        }
    }
    {
        const std::vector<TemplateBindingSet> sets = {
            make_set("First", {"(A, B)", "C"}),
            make_set("Second", {"D", "(E, F)"}),
        };
        const auto combos = build_template_arg_combos_attr_order(sets);
        t.expect(combos.size() == 4, "build_template_arg_combos_attr_order expands attribute-order rows");
        if (t.expect_size_at_least(combos.size(), 4, "build_template_arg_combos_attr_order exposes expected combinations")) {
            t.expect(combos[0].size() == 3 && combos[0][0] == "A" && combos[0][2] == "D",
                     "build_template_arg_combos_attr_order parses parenthesized first axis");
            t.expect(combos[3].size() == 3 && combos[3][0] == "C" && combos[3][1] == "E" && combos[3][2] == "F",
                     "build_template_arg_combos_attr_order parses parenthesized later axis");
        }
    }

    if (t.failures != 0) {
        std::cerr << "Total failures: " << t.failures << "\n";
        return 1;
    }
    return 0;
}
