#include "parse_core.hpp"
#include "scan_utils.hpp"
#include "validate.hpp"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

using gentest::codegen::FixtureLifetime;
using gentest::codegen::parse_attribute_list;
using gentest::codegen::ParsedAttribute;
using gentest::codegen::validate_attributes;
using gentest::codegen::validate_fixture_attributes;
using gentest::codegen::validate_namespace_attributes;

struct Run {
    int  failures = 0;
    void expect(bool ok, std::string_view msg) {
        if (!ok) {
            ++failures;
            std::cerr << "FAIL: " << msg << "\n";
        }
    }
};

auto normalize_ws(std::string value) -> std::string {
    const auto removed = std::ranges::remove_if(value, [](unsigned char c) { return std::isspace(c) != 0; });
    value.erase(removed.begin(), removed.end());
    return value;
}

int main() {
    Run t;

    // Signed preprocessor values need bitwise and arithmetic-shift semantics.
    {
        const std::unordered_map<std::string, std::string> macros;
        auto                                               evaluate = [&](std::string_view expression) {
            return gentest::codegen::scan::ScanPpExpressionParser(expression, macros).parse();
        };
        t.expect(evaluate("~0") == -1, "preprocessor bitwise complement retains negative values");
        t.expect(evaluate("-1 & 8") == 8, "preprocessor signed bitwise and");
        t.expect(evaluate("-8 | 3") == -5, "preprocessor signed bitwise or");
        t.expect(evaluate("-1 ^ 3") == -4, "preprocessor signed bitwise xor");
        t.expect(evaluate("2 << 3") == 16, "preprocessor left shift");
        t.expect(evaluate("-8 >> 1") == -4, "preprocessor right shift retains the sign");
        t.expect(!evaluate("1 << -1").has_value(), "preprocessor rejects negative left-shift counts");
        t.expect(!evaluate("1 >> -1").has_value(), "preprocessor rejects negative right-shift counts");
        t.expect(!evaluate("1 << 64").has_value(), "preprocessor rejects overflowing left-shift counts");
        t.expect(!evaluate("1 >> 64").has_value(), "preprocessor rejects overflowing right-shift counts");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("suite/a"), tag("slow", "linux"), req("#1"), owner("bar"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(diags.empty(), "valid attributes produce no diagnostics");
        t.expect(summary.had_error == false, "valid attributes should not error");
        t.expect(summary.case_name && *summary.case_name == "suite/a", "test name parsed");
        auto has = [&](std::string_view needle) {
            for (const auto &s : summary.tags)
                if (s == needle)
                    return true;
            return false;
        };
        t.expect(has("slow"), "flag 'slow' present");
        t.expect(has("linux"), "flag 'linux' present");
        t.expect(!has("owner=bar"), "owner does not create a tag");
        t.expect(summary.owner && *summary.owner == "bar", "owner value is available as structured metadata");
        t.expect(summary.requirements.size() == 1 && summary.requirements[0] == "#1", "single req present");
    }

    {
        auto attrs =
            parse_attribute_list(R"(gentest::test("suite/scoped"), gentest::tag("slow"), gentest::req("#2"), gentest::owner("ops"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(diags.empty(), "scoped gentest:: attributes produce no diagnostics");
        t.expect(summary.had_error == false, "scoped gentest:: attributes should not error");
        t.expect(summary.case_name && *summary.case_name == "suite/scoped", "scoped test name parsed");
        auto has = [&](std::string_view needle) {
            for (const auto &s : summary.tags)
                if (s == needle)
                    return true;
            return false;
        };
        t.expect(has("slow"), "scoped flag is normalized");
        t.expect(!has("owner=ops"), "scoped owner does not create a tag");
        t.expect(summary.owner && *summary.owner == "ops", "scoped owner is available as structured metadata");
        t.expect(summary.requirements.size() == 1 && summary.requirements[0] == "#2", "scoped req present");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("suite/other"), other::slow)");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "non-gentest scoped attribute errors");
        t.expect(!diags.empty(), "non-gentest scoped attribute reports a diagnostic");
    }

    // Distinct names must not collapse to the same C string at registration.
    for (const auto *source : {R"(test("x\0y"))", R"(bench("x\0y"))", R"(benchmark("x\0y"))", R"(jitter("x\0y"))"}) {
        std::vector<std::string> errors;
        const auto summary = validate_attributes(parse_attribute_list(source), [&](const auto &msg) { errors.push_back(msg); });
        t.expect(summary.had_error && errors == std::vector<std::string>{"case names cannot contain NUL"},
                 std::string("reject embedded NUL in ") + source);
    }

    // Tags are user labels; only the death attribute controls execution.
    {
        auto attrs =
            parse_attribute_list(R"(test("labels"), tag("GPU", "linux", "windows", "death"), tag("gpu", "feature;parser"), owner("qa"))");
        auto summary = validate_attributes(attrs, [&](const std::string &) { t.expect(false, "valid custom tags"); });
        t.expect(summary.tags == std::vector<std::string>{"GPU", "linux", "windows", "death", "feature;parser"},
                 "tags deduplicate case-insensitively and preserve spelling");
        t.expect(!summary.is_death && summary.owner == "qa", "labels and owner have no death semantics");
        summary = validate_attributes(parse_attribute_list("death"), [&](const std::string &) { t.expect(false, "death is valid"); });
        t.expect(summary.is_death && summary.tags.empty(), "death creates behavior without a tag");
        for (const auto *source :
             {"tag", "tag()", R"(tag("a" + "b"))", "tag(42)", "tag(label)", "tag(\"\")", "death(\"x\")", "fast", "slow", "linux", "windows",
              "typo", R"(tag("\x{67}pu"))", R"(tag("bad\x{0}label"))", R"(tag("\u{67}pu"))", R"(tag("\o{147}pu"))",
              R"(tag("\N{LATIN SMALL LETTER G}pu"))", R"(tag("\e"))", R"(tag("\x100"))"}) {
            std::vector<std::string> errors;
            auto invalid = validate_attributes(parse_attribute_list(source), [&](const std::string &msg) { errors.push_back(msg); });
            t.expect(invalid.had_error && !errors.empty(), std::string("invalid attribute rejected: ") + source);
        }
        summary = validate_attributes(parse_attribute_list(R"test(tag(R"label(feature;[gpu])label", "quoted\"label", "path\\name"))test"),
                                      [&](const std::string &) { t.expect(false, "raw and escaped labels are valid"); });
        t.expect(summary.tags == std::vector<std::string>{"feature;[gpu]", "quoted\"label", "path\\name"},
                 "string labels decode without losing punctuation");
        summary = validate_attributes(parse_attribute_list(R"test(tag("GPU", "\147\x70\u0075", R"(\x{67}pu)"))test"),
                                      [&](const std::string &) { t.expect(false, "C++20 escapes and raw labels are valid"); });
        t.expect(summary.tags == std::vector<std::string>{"GPU", R"(\x{67}pu)"},
                 "decoded C++20 escapes deduplicate while raw escapes stay literal");
        std::vector<std::string> nul_errors;
        auto nul = validate_attributes(parse_attribute_list(R"(tag("bad\0label"))"), [&](const auto &msg) { nul_errors.push_back(msg); });
        t.expect(nul.had_error && !nul_errors.empty(), "embedded NUL cannot silently truncate a generated label");
        const auto attrs2 = parse_attribute_list(R"(tag("gpu"))");
        t.expect(validate_fixture_attributes(attrs2, [](const auto &) {}).had_error, "tags cannot annotate fixtures");
        t.expect(validate_namespace_attributes(attrs2, [](const auto &) {}).had_error, "tags cannot annotate namespaces");
    }

    // Range/linspace/geom/logspace parse smoke
    {
        auto attrs =
            parse_attribute_list(R"(test("x"), range(i, 1, 2, 9), linspace(x, 0.0, 1.0, 5), geom(n, 1, 2, 4), logspace(f, -3, 3, 7))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "param generators parse without error");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), test("y"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "duplicate 'test' errors");
        t.expect(!diags.empty(), "duplicate 'test' reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(linux, windows, test("x"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "removed platform attributes error");
        t.expect(!diags.empty(), "removed attributes report a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), req())");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "req without arguments errors");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), owner("a"), owner("b"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "duplicate owner errors");
        t.expect(summary.owner && *summary.owner == "a", "duplicate owner retains the first valid structured value");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), gpu)");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "unknown gentest flag errors");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), not_allowed("value"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "unknown gentest value attribute errors");
        t.expect(!diags.empty(), "unknown value attribute reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(fixture(suite))");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "fixture(suite) should validate");
        t.expect(summary.lifetime == FixtureLifetime::MemberSuite, "fixture(suite) lifetime");
        t.expect(diags.empty(), "fixture(suite) should not report diagnostics");
    }

    {
        auto                     attrs = parse_attribute_list(R"(fixture(global))");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "fixture(global) should validate");
        t.expect(summary.lifetime == FixtureLifetime::MemberGlobal, "fixture(global) lifetime");
        t.expect(diags.empty(), "fixture(global) should not report diagnostics");
    }

    {
        auto                     attrs = parse_attribute_list(R"(fixture(suite), fixture(global))");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "duplicate fixture attribute errors");
        t.expect(!diags.empty(), "duplicate fixture attribute reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(fixture())");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "fixture without scope errors");
        t.expect(!diags.empty(), "fixture without scope reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(fixture(suite, global))");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "fixture with multiple scopes errors");
        t.expect(!diags.empty(), "fixture with multiple scopes reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(fixture(local))");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "fixture(local) errors");
        t.expect(!diags.empty(), "fixture(local) reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(slow)");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "unknown class flag errors");
        t.expect(!diags.empty(), "unknown class flag reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(owner("ops", "runtime"))");
        std::vector<std::string> diags;
        auto                     summary = validate_fixture_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "unknown class value attribute errors");
        t.expect(!diags.empty(), "unknown class value attribute reports a diagnostic");
    }

    // The namespace attribute suite(...) was removed in gentest 2.0.0. Every
    // spelling and argument list reports the removal once, with the replacements.
    {
        const auto is_suite_removal = [](const std::string &diag) {
            return diag.find("namespace attribute 'suite' was removed in gentest 2.0.0") != std::string::npos &&
                   diag.find("test(\"...\")") != std::string::npos && diag.find("separate test executables") != std::string::npos;
        };
        for (const std::string_view list :
             {R"(suite("codegen/ns"))", R"(suite("a"), suite("b"))", R"(suite())", R"(suite("a", "b"))", R"(suite(""))", R"(Suite("x"))"}) {
            auto                     attrs = parse_attribute_list(list);
            std::vector<std::string> diags;
            auto                     summary = validate_namespace_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
            const std::string        label   = std::string("namespace attribute list ") + std::string(list);
            t.expect(summary.had_error, label + " errors");
            t.expect(diags.size() == 1 && is_suite_removal(diags.front()), label + " reports the suite removal once");
        }

        auto                     attrs = parse_attribute_list(R"(suite("a"), slow)");
        std::vector<std::string> diags;
        auto                     summary = validate_namespace_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "suite removal with another namespace attribute errors");
        t.expect(diags.size() == 2 && is_suite_removal(diags.front()) && diags.back() == "unknown gentest namespace attribute 'slow'",
                 "suite removal does not hide another unknown namespace attribute");
    }

    {
        auto                     attrs = parse_attribute_list(R"(slow)");
        std::vector<std::string> diags;
        auto                     summary = validate_namespace_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "unknown namespace flag errors");
        t.expect(!diags.empty(), "unknown namespace flag reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(owner("ops", "runtime"))");
        std::vector<std::string> diags;
        auto                     summary = validate_namespace_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "unknown namespace value attribute errors");
        t.expect(!diags.empty(), "unknown namespace value attribute reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(bench("x"), bench("y"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "duplicate bench errors");
        t.expect(!diags.empty(), "duplicate bench reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(bench("x"), items_per_call(1024))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "items_per_call is valid on bench");
        t.expect(diags.empty(), "items_per_call should not report diagnostics");
        t.expect(summary.items_per_call == 1024, "items_per_call value is recorded");
    }

    {
        auto                     attrs = parse_attribute_list(R"(jitter("x"), ops_per_call(7))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "ops_per_call alias is valid on jitter");
        t.expect(summary.items_per_call == 7, "ops_per_call value is recorded");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), items_per_call(2))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "items_per_call without measured kind errors");
        t.expect(!diags.empty(), "items_per_call without measured kind reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(bench("x"), items_per_call(0))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "items_per_call rejects zero");
        t.expect(!diags.empty(), "items_per_call zero reports a diagnostic");
    }

    {
        const std::vector<std::string> invalid_item_counts{
            R"(bench("x"), items_per_call(1), items_per_call(2))",
            R"(bench("x"), items_per_call(1), ops_per_call(2))",
            R"(bench("x"), items_per_call())",
            R"(bench("x"), items_per_call(1, 2))",
            R"(bench("x"), items_per_call(010))",
            R"(bench("x"), items_per_call(0x10))",
            R"(bench("x"), items_per_call(0b10000))",
            R"(bench("x"), items_per_call(1'000))",
            R"(bench("x"), items_per_call(16u))",
            R"(bench("x"), items_per_call(foo))",
            R"(bench("x"), items_per_call(-1))",
            R"(bench("x"), items_per_call(18446744073709551616))",
        };
        for (const auto &source : invalid_item_counts) {
            auto                     attrs = parse_attribute_list(source);
            std::vector<std::string> diags;
            auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
            t.expect(summary.had_error, "invalid items_per_call form errors: " + source);
            t.expect(!diags.empty(), "invalid items_per_call form reports a diagnostic: " + source);
        }
    }

    {
        auto attrs =
            parse_attribute_list(R"(benchmark("x"), bench_once, bench_warmup(0), bench_time("supplied"), tag("fast"), owner("qa"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error && diags.empty(), "once supplied benchmark metadata is valid with explicit zero warmup");
        t.expect(summary.is_benchmark && summary.benchmark.once && summary.benchmark.supplied_time,
                 "benchmark alias records once execution and supplied timing");
        t.expect(summary.benchmark.warmup_epochs == 0, "explicit zero warmup remains distinct from omitted warmup");
        t.expect(summary.tags == std::vector<std::string>{"fast"}, "benchmark controls do not become generic tags");
    }

    {
        const auto attrs   = parse_attribute_list(R"(bench("x"))");
        const auto summary = validate_attributes(attrs, [&](const std::string &) { t.expect(false, "default benchmark is valid"); });
        t.expect(!summary.benchmark.once && !summary.benchmark.supplied_time && !summary.benchmark.warmup_epochs,
                 "ordinary benchmarks preserve calibrated runner timing with unspecified warmup");
    }

    {
        const auto attrs   = parse_attribute_list(R"(bench_time("runner"), bench_warmup(7), bench("x"))");
        const auto summary = validate_attributes(attrs, [&](const std::string &) { t.expect(false, "calibrated warmup is valid"); });
        t.expect(!summary.benchmark.once && !summary.benchmark.supplied_time && summary.benchmark.warmup_epochs == 7,
                 "warmup and explicit runner timing are order independent");
    }

    {
        const std::vector<std::string> invalid_benchmark_options{
            R"(test("x"), bench_once)",
            R"(jitter("x"), bench_once)",
            R"(bench_once)",
            R"(test("x"), bench_warmup(0))",
            R"(jitter("x"), bench_time("runner"))",
            R"(bench("x"), test("x"), bench_once)",
            R"(bench("x"), jitter("x"), bench_once)",
            R"(bench("x"), bench_time("supplied"))",
            R"(bench("x"), bench_once, bench_warmup(1))",
            R"(bench("x"), bench_once, bench_once)",
            R"(bench("x"), bench_once(0))",
            R"(bench("x"), bench_warmup(0), bench_warmup(0))",
            R"(bench("x"), bench_warmup())",
            R"(bench("x"), bench_warmup(1, 2))",
            R"(bench("x"), bench_warmup(-1))",
            R"(bench("x"), bench_warmup(01))",
            R"(bench("x"), bench_warmup(0x10))",
            R"(bench("x"), bench_warmup(1.5))",
            R"(bench("x"), bench_warmup(1u))",
            R"(bench("x"), bench_warmup("1"))",
            R"(bench("x"), bench_warmup(18446744073709551616))",
            R"(bench("x"), bench_time())",
            R"(bench("x"), bench_time("cpu"))",
            R"(bench("x"), bench_time(runner))",
            R"(bench("x"), bench_time("runner", "supplied"))",
            R"(bench("x"), bench_time("runner"), bench_time("runner"))",
        };
        for (const auto &source : invalid_benchmark_options) {
            const auto               attrs = parse_attribute_list(source);
            std::vector<std::string> diags;
            const auto               summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
            t.expect(summary.had_error && !diags.empty(), "invalid benchmark metadata reports an error: " + source);
        }
    }

    {
        auto                     attrs = parse_attribute_list(R"(bench)");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "bare bench errors");
        t.expect(!diags.empty(), "bare bench reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(baseline("x"), bench("b"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "baseline arguments error");
        t.expect(!diags.empty(), "baseline arguments report a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(baseline, test("x"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "baseline without measured kind errors");
        t.expect(!diags.empty(), "baseline without measured kind reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(jitter("x"), jitter("y"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "duplicate jitter errors");
        t.expect(!diags.empty(), "duplicate jitter reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(jitter)");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "bare jitter errors");
        t.expect(!diags.empty(), "bare jitter reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), skip("first", "second"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "skip with multiple reasons should validate");
        t.expect(summary.should_skip, "skip marks the case");
        t.expect(summary.skip_reason == "first, second", "skip reasons are joined");
        t.expect(diags.empty(), "skip with multiple reasons should not report diagnostics");
    }

    {
        auto                     attrs = parse_attribute_list(R"(template())");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "template without args errors");
        t.expect(!diags.empty(), "template without args reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(template("", int), test("templated-empty-param"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "template empty parameter name errors");
        t.expect(!diags.empty(), "template empty parameter name reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(parameters(v))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "parameters without values errors");
        t.expect(!diags.empty(), "parameters without values reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), range(i, "1:2:5"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "range string form should validate");
        t.expect(summary.parameter_ranges.size() == 1, "range string form records one range");
        if (summary.parameter_ranges.size() == 1) {
            t.expect(summary.parameter_ranges[0].start == "1", "range string form start");
            t.expect(summary.parameter_ranges[0].step == "2", "range string form step");
            t.expect(summary.parameter_ranges[0].end == "5", "range string form end");
        }
    }

    {
        auto                     attrs = parse_attribute_list(R"(range(i, "1:2"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "malformed range string errors");
        t.expect(!diags.empty(), "malformed range string reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(range(i, 1, 2))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "range with invalid arity errors");
        t.expect(!diags.empty(), "range with invalid arity reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(linspace(i, 0, 1))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "linspace with invalid arity errors");
        t.expect(!diags.empty(), "linspace with invalid arity reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(geom(i, 1, 2))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "geom with invalid arity errors");
        t.expect(!diags.empty(), "geom with invalid arity reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(logspace(i, 0, 1))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "logspace with invalid arity errors");
        t.expect(!diags.empty(), "logspace with invalid arity reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), logspace(i, 0, 3, 4, 2))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "logspace with explicit base should validate");
        t.expect(summary.parameter_logspaces.size() == 1, "logspace with explicit base records one spec");
        if (summary.parameter_logspaces.size() == 1) {
            t.expect(summary.parameter_logspaces[0].base == "2", "logspace with explicit base stores base");
        }
    }

    {
        auto                     attrs = parse_attribute_list(R"(parameters_pack((a)))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "parameters_pack without rows errors");
        t.expect(!diags.empty(), "parameters_pack without rows reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(parameters_pack((), (1)))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "parameters_pack with empty names errors");
        t.expect(!diags.empty(), "parameters_pack with empty names reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(parameters_pack((a, b), (1)))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "parameters_pack arity mismatch errors");
        t.expect(!diags.empty(), "parameters_pack arity mismatch reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), fixtures(LegacyFx))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "removed fixtures attribute errors");
        t.expect(!diags.empty(), "removed fixtures attribute reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), death, death)");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "duplicate flag errors");
        t.expect(!diags.empty(), "duplicate flag reports a diagnostic");
    }

    {
        auto                     attrs = parse_attribute_list(R"(test("x"), owner("ops", "runtime"))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(summary.had_error, "owner with invalid arity errors");
        t.expect(!diags.empty(), "owner with invalid arity reports a diagnostic");
        t.expect(!summary.owner, "owner with invalid arity does not produce structured metadata");
    }

    // Regression: split_arguments must treat '<...>' as a nesting delimiter so template commas
    // do not split a single argument into multiple pieces.
    {
        auto attrs = parse_attribute_list(R"(template(T, std::pair<int, int>), test("templated"))");
        t.expect(attrs.size() == 2, "template regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "template", "template regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 2, "template regression: template argument count");
            if (attrs[0].arguments.size() >= 2) {
                t.expect(attrs[0].arguments[0] == "T", "template regression: parameter name preserved");
                t.expect(normalize_ws(attrs[0].arguments[1]) == "std::pair<int,int>", "template regression: template type preserved");
            }
        }
    }

    // Regression: spaced template argument lists should be preserved as a single argument.
    {
        auto attrs = parse_attribute_list(R"(template(T, std::pair <int, int>), test("templated-space"))");
        t.expect(attrs.size() == 2, "template spacing regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].arguments.size() == 2, "template spacing regression: template argument count");
            if (attrs[0].arguments.size() == 2) {
                t.expect(normalize_ws(attrs[0].arguments[1]) == "std::pair<int,int>",
                         "template spacing regression: template type preserved");
            }
        }
    }

    // Regression: qualifiers after closing angle must still keep a single template argument.
    {
        auto attrs = parse_attribute_list(R"(template(T, std::pair<int, int> const&), test("templated-qual"))");
        t.expect(attrs.size() == 2, "template qualifier regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].arguments.size() == 2, "template qualifier regression: template argument count");
            if (attrs[0].arguments.size() == 2) {
                t.expect(normalize_ws(attrs[0].arguments[1]) == "std::pair<int,int>const&",
                         "template qualifier regression: type preserved");
            }
        }
    }

    // Regression: nested templates with trailing qualifiers should remain a single argument.
    {
        auto attrs = parse_attribute_list(R"(template(T, std::vector<std::array<int,2>> const), test("templated-nested"))");
        t.expect(attrs.size() == 2, "template nested regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].arguments.size() == 2, "template nested regression: template argument count");
            if (attrs[0].arguments.size() == 2) {
                t.expect(normalize_ws(attrs[0].arguments[1]) == "std::vector<std::array<int,2>>const",
                         "template nested regression: type preserved");
            }
        }
    }

    // Regression: '<' in comparison expressions must not start angle-depth tracking.
    {
        auto attrs = parse_attribute_list(R"(parameters(value, 1<2, 3), test("cmp"))");
        t.expect(attrs.size() == 2, "comparison regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "parameters", "comparison regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 3, "comparison regression: argument count preserved");
            if (attrs[0].arguments.size() == 3) {
                t.expect(attrs[0].arguments[1] == "1<2", "comparison regression: middle argument preserved");
                t.expect(attrs[0].arguments[2] == "3", "comparison regression: trailing argument preserved");
            }
        }
    }

    // Regression: identifier-based relational expressions must also split correctly.
    {
        auto attrs = parse_attribute_list(R"(parameters(v, a < b, c > d, 42), test("cmp-ident"))");
        t.expect(attrs.size() == 2, "comparison identifier regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "parameters", "comparison identifier regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 4, "comparison identifier regression: argument count preserved");
            if (attrs[0].arguments.size() == 4) {
                t.expect(attrs[0].arguments[1] == "a < b", "comparison identifier regression: arg1");
                t.expect(attrs[0].arguments[2] == "c > d", "comparison identifier regression: arg2");
                t.expect(attrs[0].arguments[3] == "42", "comparison identifier regression: arg3");
            }
        }
    }

    // Regression: compact identifier comparisons must also split correctly.
    {
        auto attrs = parse_attribute_list(R"(parameters(v, a<b, c>d, 42), test("cmp-ident-compact"))");
        t.expect(attrs.size() == 2, "comparison compact identifier regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "parameters", "comparison compact identifier regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 4, "comparison compact identifier regression: argument count preserved");
            if (attrs[0].arguments.size() == 4) {
                t.expect(attrs[0].arguments[1] == "a<b", "comparison compact identifier regression: arg1");
                t.expect(attrs[0].arguments[2] == "c>d", "comparison compact identifier regression: arg2");
                t.expect(attrs[0].arguments[3] == "42", "comparison compact identifier regression: arg3");
            }
        }
    }

    // Regression: digit separators must not be treated as char-literal delimiters.
    {
        auto attrs = parse_attribute_list(R"(parameters(v, 1'000, 2), test("digit-sep"))");
        t.expect(attrs.size() == 2, "digit separator regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "parameters", "digit separator regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 3, "digit separator regression: argument count preserved");
            if (attrs[0].arguments.size() == 3) {
                t.expect(attrs[0].arguments[1] == "1'000", "digit separator regression: middle argument preserved");
                t.expect(attrs[0].arguments[2] == "2", "digit separator regression: trailing argument preserved");
            }
        }
    }

    // Regression: template first argument can be non-type literals.
    {
        auto attrs = parse_attribute_list(R"(template(T, Mat<3,4>), test("templated-nontype"))");
        t.expect(attrs.size() == 2, "template non-type regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].arguments.size() == 2, "template non-type regression: template argument count");
            if (attrs[0].arguments.size() == 2) {
                t.expect(normalize_ws(attrs[0].arguments[1]) == "Mat<3,4>", "template non-type regression: value preserved");
            }
        }
    }

    // Regression: char literals containing '>' must not terminate template parsing.
    {
        auto attrs = parse_attribute_list(R"(template(T, std::integral_constant<char, '>'>), test("templated-char-literal"))");
        t.expect(attrs.size() == 2, "template char literal regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].arguments.size() == 2, "template char literal regression: template argument count");
            if (attrs[0].arguments.size() == 2) {
                t.expect(normalize_ws(attrs[0].arguments[1]) == "std::integral_constant<char,'>'>",
                         "template char literal regression: type preserved");
            }
        }
    }

    // Raw-string punctuation must not split tuple cells or change their C++ spelling.
    {
        auto attrs = parse_attribute_list(
            R"attrs(test("raw-pack"), parameters_pack((s, n), (R"tag(a",b)tag", 7), (u8R"other(()"[,]>)other", 9)))attrs");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error && diags.empty(), "raw-string pack validates");
        t.expect(summary.param_packs.size() == 1, "raw-string pack is retained");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].names == std::vector<std::string>{"s", "n"}, "raw-string pack names");
            const std::vector<std::vector<std::string>> expected{{R"expr(R"tag(a",b)tag")expr", "7"},
                                                                 {R"expr(u8R"other(()"[,]>)other")expr", "9"}};
            std::vector<std::vector<std::string>>       values;
            for (const auto &row : summary.param_packs[0].rows) {
                t.expect(row.id.empty(), "unnamed row has no identifier");
                values.push_back(row.values);
            }
            t.expect(values == expected, "raw-string cells retain exact spelling and row boundaries");
        }
        auto expressions = gentest::codegen::split_expression_list(R"expr("quoted,cell", R"(raw",cell)", 3)expr");
        t.expect(expressions == std::vector<std::string>{R"("quoted,cell")", R"expr(R"(raw",cell)")expr", "3"},
                 "expression splitting preserves ordinary and raw string literals");
    }

    // Commas split arguments only outside brackets, literals and template
    // argument lists.
    {
        const std::vector<std::pair<std::string_view, std::vector<std::string>>> splits{
            {"alpha, std::pair<int, long>, func('x', \"y,z\"), tail", {"alpha", "std::pair<int, long>", "func('x', \"y,z\")", "tail"}},
            {"value < other, tail", {"value < other", "tail"}},
            {"Map<int, Vec<Vec<int>>, Less>, tail", {"Map<int, Vec<Vec<int>>, Less>", "tail"}},
            {"Map<Vec<Vec<int> >, int>{}, 2", {"Map<Vec<Vec<int> >, int>{}", "2"}},
            {"std::less<>, std::map<int, long, std::less<>>, tail", {"std::less<>", "std::map<int, long, std::less<>>", "tail"}},
            {"std::array<Vec3<float>, 2>, std::pair<Vec2<int, int>, int>",
             {"std::array<Vec3<float>, 2>", "std::pair<Vec2<int, int>, int>"}},
            {"Pick<(1 > 0), int>, Bits<1 << 2, int>, Less<3 < 4, int>", {"Pick<(1 > 0), int>", "Bits<1 << 2, int>", "Less<3 < 4, int>"}},
            {"Text<\"a>,b\", 1>, Member<&Type::field, 2>, Not<!flag, 3>",
             {"Text<\"a>,b\", 1>", "Member<&Type::field, 2>", "Not<!flag, 3>"}},
            {R"lit(Raw<R"x(>",)x", 1>, Tag<'>', 2>, Tag<u8'x', 3>)lit", {R"lit(Raw<R"x(>",)x", 1>)lit", "Tag<'>', 2>", "Tag<u8'x', 3>"}},
            {"Type<decltype(p->x), int>, p->x, q->y", {"Type<decltype(p->x), int>", "p->x", "q->y"}},
            {"3 < x, y > (z)", {"3 < x", "y > (z)"}},
            {"1'000 < x, u'x', 0x1F'FF", {"1'000 < x", "u'x'", "0x1F'FF"}},
            {"(lo < hi), hi > (lo)", {"(lo < hi)", "hi > (lo)"}},
            {"Wrap<const T, int> const, Wrap<int, T> volatile, Thing<int, T> named{1, 2}",
             {"Wrap<const T, int> const", "Wrap<int, T> volatile", "Thing<int, T> named{1, 2}"}},
        };
        for (const auto &[text, items] : splits) {
            const auto split = gentest::codegen::split_expressions(text);
            t.expect(split.items == items && !split.had_empty_item, "expression split: " + std::string(text));
        }

        for (const std::string_view text : {"left,,right", "left,right,", ",left,right"}) {
            const auto split = gentest::codegen::split_expressions(text);
            t.expect(split.items == std::vector<std::string>{"left", "right"} && split.had_empty_item, "empty item: " + std::string(text));
        }
    }

    // Literals are read as the compiler reads them. Names never keep quotes.
    {
        using gentest::codegen::parse_string_literal;
        const std::vector<std::pair<std::string_view, std::string>> literals{
            {R"lit("a" "b")lit", "ab"},
            {R"lit("a""b" "\x41" "1")lit", "abA1"},
            {R"lit(R"(a\n)" "b\n")lit", "a\\nb\n"},
            {R"lit( R"x(")")x" )lit", "\")\""},
            {R"lit("")lit", ""},
        };
        for (const auto &[text, value] : literals) {
            const auto literal = parse_string_literal(text);
            t.expect(literal && literal->value == value && literal->supported_escapes, "string literal: " + std::string(text));
        }
        t.expect(parse_string_literal(R"lit("ok" "\q")lit") && !parse_string_literal(R"lit("ok" "\q")lit")->supported_escapes,
                 "an unknown escape is reported");

        const std::vector<std::string_view> expressions{
            "",
            "name",
            R"lit(NAME "b")lit",
            R"lit("a" NAME)lit",
            R"lit("a" + "b")lit",
            R"lit(L"a")lit",
            R"lit(u8R"(a)")lit",
            R"lit("a"sv)lit",
            R"lit("a" 'b')lit",
            R"lit("a\")lit",
            R"lit("a)lit",
            R"lit(R"x(a)")lit",
        };
        for (const auto text : expressions) {
            t.expect(!parse_string_literal(text), "not a string literal: " + std::string(text));
        }

        std::vector<std::string> diags;
        const auto               summary = validate_attributes(
            parse_attribute_list(
                R"attrs(test("long " "name"), skip(R"(raw "reason")", "b" "c"), owner("a" "b"), req("R" "1", bare), tag("x" "y"),
                                         template(Text, "a" "b", R"(c)", Fixed), parameters(s, "d" "e")))attrs"),
            [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error && diags.empty(), "joined and raw literals validate");
        t.expect(summary.case_name == std::optional<std::string>{"long name"}, "test name is joined");
        t.expect(summary.skip_reason == R"(raw "reason", bc)", "skip reasons are decoded");
        t.expect(summary.owner == std::optional<std::string>{"ab"}, "owner is joined");
        t.expect(summary.requirements == std::vector<std::string>{"R1", "bare"}, "requirement IDs are joined");
        t.expect(summary.tags == std::vector<std::string>{"xy"}, "tags are joined");
        if (summary.template_sets.size() == 1 && summary.parameter_sets.size() == 1) {
            const auto &set = summary.template_sets.front();
            t.expect(set.candidates == std::vector<std::string>{"ab", R"lit(R"(c)")lit", "Fixed"},
                     "template bindings lose only plain quotes");
            t.expect(set.literals == std::vector<std::string>{R"lit("a" "b")lit", R"lit(R"(c)")lit", ""}, "template literals are kept");
            t.expect(summary.parameter_sets.front().values == std::vector<std::string>{R"lit("d" "e")lit"}, "parameter literals are kept");
        } else {
            t.expect(false, "one template and one parameter set");
        }

        for (const std::string attribute : {"test", "bench", "jitter", "req", "skip", "owner"}) {
            for (const std::string argument : {R"lit(NAME "b")lit", R"lit(u8"b")lit", R"lit("a" + "b")lit"}) {
                diags.clear();
                std::string text = attribute;
                text.append("(").append(argument).append(")");
                const auto invalid = validate_attributes(parse_attribute_list(text), [&](const std::string &m) { diags.push_back(m); });
                t.expect(invalid.had_error && diags.size() == 1 && diags.front().find("cannot evaluate " + argument) != std::string::npos,
                         "rejected: " + text);
            }
        }
    }

    // Row IDs are decoded independently of the C++ values passed to a case.
    {
        const auto attrs =
            parse_attribute_list(R"attrs(test, parameter_rows((s, n), ("empty, " R"(input)", "", 7), ("\u03BB", "a,b", 9)))attrs");
        std::vector<std::string> diags;
        const auto               summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error && diags.empty(), "named rows validate");
        t.expect(summary.param_packs.size() == 1, "named pack is retained");
        if (summary.param_packs.size() == 1) {
            const auto &rows = summary.param_packs.front().rows;
            t.expect(rows.size() == 2, "named pack retains both rows");
            if (rows.size() == 2) {
                t.expect(rows[0].id == "empty, input" && rows[0].values == std::vector<std::string>{R"("")", "7"},
                         "identifier is removed from the value tuple");
                t.expect(rows[1].id == "\xCE\xBB" && rows[1].values == std::vector<std::string>{R"("a,b")", "9"},
                         "Unicode identifier is decoded while value spelling is preserved");
            }
        }
    }
    {
        const std::vector<std::pair<std::string_view, std::string_view>> failures{
            {R"attrs(("dup", 1), ("\x64up", 2))attrs", "duplicate row ID 'dup'"},
            {R"attrs(("with id", 1), (2))attrs", "requires an ID on every row"},
            {R"attrs(("", 1))attrs", "nonblank UTF-8 string literal"},
            {R"attrs(("   ", 1))attrs", "nonblank UTF-8 string literal"},
            {R"attrs(("a\nb", 1))attrs", "no control characters"},
            {R"attrs(("a\0b", 1))attrs", "no control characters"},
            {R"attrs(("\xFF", 1))attrs", "UTF-8 string literal"},
            {R"attrs(("\q", 1))attrs", "valid escapes"},
            {R"attrs(("a" + "b", 1))attrs", "UTF-8 string literal"},
            {R"attrs((1, 2))attrs", "expected 1 value per row, got 2"},
        };
        for (const std::string spelling : {"parameter_rows", "parameters_pack"}) {
            for (const auto &[rows, expected] : failures) {
                const auto               attrs = parse_attribute_list("test, " + spelling + "((n), " + std::string(rows) + ")");
                std::vector<std::string> diags;
                const auto               summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
                t.expect(summary.had_error && std::ranges::any_of(diags,
                                                                  [&](const auto &diag) {
                                                                      return diag.find(spelling) != std::string::npos &&
                                                                             diag.find(expected) != std::string::npos;
                                                                  }),
                         spelling + " rejection: " + std::string(rows));
            }
        }
    }

    // Regression: comment markers inside string, character and raw-string
    // literals are text and must not hide later directives.
    {
        using gentest::codegen::scan::strip_comments_for_line_scan;
        gentest::codegen::scan::LineScanState state;
        const bool                           &in_block_comment = state.in_block_comment;
        const auto                            strip = [&](std::string_view line) { return strip_comments_for_line_scan(line, state); };
        std::string                           out   = strip(R"(#define GLOB_PATTERN "src/*.cpp")");
        t.expect(out == R"(#define GLOB_PATTERN "src/*.cpp")", "block-comment opener inside a string literal is kept");
        t.expect(!in_block_comment, "string literal does not open a block comment");
        t.expect(strip("export module demo.cases;") == "export module demo.cases;", "module declaration after a glob literal is visible");
        t.expect(strip(R"(const char *url = "http://example.com"; // trailing)") == R"(const char *url = "http://example.com"; )",
                 "line-comment marker inside a string literal is kept");
        t.expect(strip(R"(char slash = '/'; char star = '*'; /* gone */ int x;)") == "char slash = '/'; char star = '*';  int x;",
                 "character literals are skipped");
        t.expect(strip(R"(auto quoted = "a \" /* b"; int y; /* open)") == R"(auto quoted = "a \" /* b"; int y; )",
                 "escaped quotes do not end a string literal");
        t.expect(in_block_comment, "a real block comment still opens");
        t.expect(strip("still comment */ import demo.dep;") == " import demo.dep;", "a real block comment still closes");
        t.expect(strip(R"(auto raw = R"x(// not /* a comment)x"; int z; // gone)") == R"(auto raw = R"x(// not /* a comment)x"; int z; )",
                 "raw string literals are skipped");
        t.expect(strip("int big = 1'000'000; /* gone */ int w;") == "int big = 1'000'000;  int w;",
                 "digit separators do not open a character literal");
        t.expect(!in_block_comment, "no block comment remains open");

        // The text of a raw string continues across lines.
        t.expect(strip(R"outer(auto v = u8R"x(open; /* text)outer") == R"outer(auto v = u8R"x(open; /* text)outer", "raw string opens");
        t.expect(strip("export module fake; // text").empty(), "raw string text is no code");
        t.expect(strip("#if 0 )\" )y\"").empty(), "raw string text is no directive");
        t.expect(strip(R"outer(done)x"; int w; // gone)outer") == "; int w; ", "code after a raw string is visible");
        t.expect(strip(R"outer(R"(a)" + R"(b)outer") == R"outer(R"(a)" + R"(b)outer", "a second raw string stays open");
        t.expect(strip(")\" + FOR\"(\"; int v; // gone") == " + FOR\"(\"; int v; ", "a name that ends in R starts no raw string");
        t.expect(state.raw_string_terminator.empty() && !in_block_comment, "no literal or comment remains open");
    }

    // Module declarations are found behind a byte order mark, with attributes
    // and after text that only looks like one.
    {
        namespace scan = gentest::codegen::scan;
        t.expect(scan::parse_named_module_name_from_scan_line(R"(export module demo.cases:part [[deprecated("a;b")]];)") ==
                     "demo.cases:part",
                 "module attributes follow the name");
        t.expect(scan::parse_imported_module_name_from_scan_line("import demo.dep [[vendor::hint]];") == "demo.dep",
                 "import attributes follow the name");
        t.expect(scan::split_scan_statements(R"(auto text = "a; module top;"; module real;)") ==
                     std::vector<std::string>{R"(auto text = "a; module top;";)", "module real;"},
                 "semicolons in literals end no statement");

        const auto first_name = [](std::string_view text) {
            scan::ScanStreamState      state;
            std::optional<std::string> name;
            for (std::size_t begin = 0; begin < text.size() && !name;) {
                const auto end = std::min(text.find('\n', begin), text.size());
                for (const auto &statement :
                     scan::split_scan_statements(scan::process_scan_physical_line(text.substr(begin, end - begin), state).stripped)) {
                    name = name ? name : scan::parse_named_module_name_from_scan_line(statement);
                }
                begin = end + 1;
            }
            return name;
        };
        t.expect(first_name("\xEF\xBB\xBF"
                            "export module marked;\n") == "marked",
                 "byte order mark before a module declaration");
        t.expect(first_name("#define TEXT R\"(\nmodule top;\n)\"\nexport module real;\n") == "real", "raw string in a directive");
        t.expect(!first_name("auto text = R\"v(\nmodule top;\n)v\";\n"), "raw string text declares no module");

        const std::string marked = "\xEF\xBB\xBF"
                                   "export module marked [[deprecated(\"x\")]]; import other;\nint value;\n";
        t.expect(scan::normalize_scan_module_preamble_source(marked) ==
                     "\xEF\xBB\xBF"
                     "export module marked [[deprecated(\"x\")]];\nimport other;\nint value;\n",
                 "preamble rewriting keeps the byte order mark and attributes");
    }

    // Regression: every narrow-string escape is decoded for names; unknown
    // escapes keep their backslash instead of losing it.
    {
        using gentest::codegen::decode_string_literal;
        t.expect(decode_string_literal(R"("a\x41")") == "aA", "hex escape decodes to its byte");
        t.expect(decode_string_literal(R"("nul\0x")") == std::string("nul\0x", 5), "NUL escape keeps the following text");
        t.expect(decode_string_literal(R"("\101\7z")") == "A\az", "octal escapes decode up to three digits");
        t.expect(decode_string_literal(R"("\a\b\f\v\?\'")") == "\a\b\f\v?'", "simple escapes decode");
        t.expect(decode_string_literal(R"("é\U0001F600")") == "\xC3\xA9\xF0\x9F\x98\x80", "universal character names decode to UTF-8");
        t.expect(decode_string_literal(R"("\q\x")") == R"(\q\x)", "unknown escapes keep their backslash");
        t.expect(decode_string_literal(R"(  plain  )") == "plain", "non-literal tokens are only trimmed");

        const auto attrs = parse_attribute_list(R"(test("esc\x41"), parameters(s, "a\x41", "nul\0x", 7))");
        t.expect(attrs.size() == 2, "escape regression: two attributes");
        std::vector<std::string> diags;
        const auto               summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "escape regression: validates");
        t.expect(summary.case_name == std::optional<std::string>{"escA"}, "escape regression: test name is decoded");
        if (summary.parameter_sets.size() == 1 && summary.parameter_sets[0].values.size() == 3) {
            t.expect(summary.parameter_sets[0].values[0] == R"("a\x41")", "escape regression: literal spelling is kept");
            t.expect(summary.parameter_sets[0].values[1] == R"("nul\0x")", "escape regression: NUL literal spelling is kept");
            t.expect(summary.parameter_sets[0].values[2] == "7", "escape regression: non-literal value unchanged");
        } else {
            t.expect(false, "escape regression: one parameter set with three values");
        }
    }

    // Regression: parameters_pack tuple splitting must also keep '<...>' intact.
    {
        auto attrs =
            parse_attribute_list(R"(test("x"), parameters_pack((value), (std::pair<int, int>{1, 2}), (std::pair<int, int>{3, 4})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack regression: template commas must not trigger arity mismatch");
        t.expect(!summary.param_packs.empty(), "parameters_pack regression: pack parsed");
        if (!summary.param_packs.empty()) {
            t.expect(summary.param_packs[0].names.size() == 1, "parameters_pack regression: one parameter name");
            t.expect(summary.param_packs[0].rows.size() == 2, "parameters_pack regression: two rows");
            if (summary.param_packs[0].rows.size() >= 2) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack regression: row0 arity");
                t.expect(summary.param_packs[0].rows[1].values.size() == 1, "parameters_pack regression: row1 arity");
            }
        }
    }

    // Regression: parameters_pack must split comparison rows by commas (not treat '<' as template open).
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((a,b), (1<2, 3)))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack comparison regression: no arity mismatch");
        t.expect(summary.param_packs.size() == 1, "parameters_pack comparison regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack comparison regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 2, "parameters_pack comparison regression: row arity");
            }
        }
    }

    // Regression: parameters_pack identifier comparisons should split into two cells.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((a,b), (x < y, z > w)))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack identifier comparison regression: no arity mismatch");
        t.expect(summary.param_packs.size() == 1, "parameters_pack identifier comparison regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack identifier comparison regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 2, "parameters_pack identifier comparison regression: row arity");
            }
        }
    }

    // Regression: parameters_pack must split tuples containing digit separators.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((a,b), (1'000, 2)))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack digit separator regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack digit separator regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack digit separator regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 2, "parameters_pack digit separator regression: row arity");
            }
        }
    }

    // Regression: parameters_pack should accept spaced template syntax in tuple rows.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((v), (std::pair <int, int>{1,2})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack spacing regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack spacing regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack spacing regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack spacing regression: row arity");
            }
        }
    }

    // Regression: parameters_pack should accept qualified template expressions in rows.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((v), (std::pair<int, int> const{1,2})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack qualifier regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack qualifier regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack qualifier regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack qualifier regression: row arity");
            }
        }
    }

    // Regression: parameters_pack should accept nested templates with qualifier after closing '>>'.
    {
        auto attrs = parse_attribute_list(R"(test("x"), parameters_pack((v), (std::vector<std::array<int,2>> const{1,2})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack nested qualifier regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack nested qualifier regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack nested qualifier regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack nested qualifier regression: row arity");
            }
        }
    }

    // Regression: parameters_pack should keep scoped template + declarator rows as a single cell.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((v), (std::pair<int, int> value{1,2})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack declarator regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack declarator regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack declarator regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack declarator regression: row arity");
            }
        }
    }

    // Regression: parameters_pack should also keep spaced template declarator rows intact.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((v), (std::pair <int, int> value{1,2})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack spaced declarator regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack spaced declarator regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack spaced declarator regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack spaced declarator regression: row arity");
            }
        }
    }

    // Regression: parameters_pack should handle char literals containing '>' in template args.
    {
        auto                     attrs = parse_attribute_list(R"(test("x"), parameters_pack((v), (std::integral_constant<char, '>'>{})))");
        std::vector<std::string> diags;
        auto                     summary = validate_attributes(attrs, [&](const std::string &m) { diags.push_back(m); });
        t.expect(!summary.had_error, "parameters_pack char literal regression: no validation error");
        t.expect(summary.param_packs.size() == 1, "parameters_pack char literal regression: one pack");
        if (summary.param_packs.size() == 1) {
            t.expect(summary.param_packs[0].rows.size() == 1, "parameters_pack char literal regression: one row");
            if (summary.param_packs[0].rows.size() == 1) {
                t.expect(summary.param_packs[0].rows[0].values.size() == 1, "parameters_pack char literal regression: row arity");
            }
        }
    }

    // Regression: the outer attribute scanner must not treat ')' inside char literals as the end of the attribute.
    {
        auto attrs = parse_attribute_list(R"(template(T, std::integral_constant<char, ')'>), test("templated-char"))");
        t.expect(attrs.size() == 2, "char literal regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "template", "char literal regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 2, "char literal regression: template argument count");
            if (attrs[0].arguments.size() == 2) {
                t.expect(normalize_ws(attrs[0].arguments[1]) == "std::integral_constant<char,')'>",
                         "char literal regression: template type preserved");
            }
        }
    }

    // Regression: raw strings with ')' inside the payload must not terminate the containing attribute early.
    {
        auto attrs = parse_attribute_list(R"gent(test(R"tag(suite)raw)tag"), owner("ops"))gent");
        t.expect(attrs.size() == 2, "raw string regression: expected two attributes");
        if (!attrs.empty()) {
            t.expect(attrs[0].name == "test", "raw string regression: first attribute name");
            t.expect(attrs[0].arguments.size() == 1, "raw string regression: test argument count");
            if (attrs[0].arguments.size() == 1) {
                t.expect(attrs[0].argument_tokens[0] == R"outer(R"tag(suite)raw)tag")outer",
                         "raw string regression: raw string literal preserved");
                t.expect(attrs[0].arguments[0] == "suite)raw", "raw string regression: raw string value decoded");
            }
        }
    }

    if (t.failures) {
        std::cerr << "Total failures: " << t.failures << "\n";
        return 1;
    }
    return 0;
}
