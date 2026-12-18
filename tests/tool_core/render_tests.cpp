#include "render.hpp"
#include "templates.hpp"

#include <cstdint>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

using gentest::codegen::FixtureDeclInfo;
using gentest::codegen::FixtureLifetime;
using gentest::codegen::FixtureScope;
using gentest::codegen::FreeCallArg;
using gentest::codegen::FreeCallArgKind;
using gentest::codegen::FreeFixtureUse;
using gentest::codegen::TestCaseInfo;
using gentest::codegen::render::TraitArrays;
using gentest::codegen::render::WrapperTemplates;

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
    void excludes(std::string_view haystack, std::string_view needle, std::string_view msg) {
        expect(haystack.find(needle) == std::string_view::npos, msg);
    }
};

} // namespace

int main() {
    using namespace gentest::codegen::render;

    Run t;

    t.expect(escape_string("\\\"\n\r\t") == R"(\\\"\n\r\t)", "escape_string escapes control characters");
    t.expect(escape_string(std::string_view("a\0"
                                            "1\x1b\x7f",
                                            5)) == R"(a\0001\033\177)",
             "escape_string writes other control characters as three-digit octal escapes");
    t.expect(render_forward_decls({}, "ignored", "ignored").empty(), "render_forward_decls stays empty");
    t.contains(gentest::codegen::tpl::registration_preamble_light, "GENTEST_CASE_API_VERSION",
               "generated light preamble checks the Case API version");
    t.contains(gentest::codegen::tpl::registration_preamble_light, "gentest/detail/registration_runtime.h",
               "generated light preamble uses only the registration ABI");
    t.excludes(gentest::codegen::tpl::registration_preamble_light, "gentest/async.h",
               "generated light preamble does not parse the async implementation");
    t.contains(gentest::codegen::tpl::registration_preamble_full, "GENTEST_CASE_API_VERSION",
               "generated full preamble checks the Case API version");
    t.contains(gentest::codegen::tpl::registration_preamble_light, "GENTEST_CASE_API_HAS_OWNER",
               "generated light preamble checks the Case owner capability");
    t.contains(gentest::codegen::tpl::registration_preamble_full, "GENTEST_CASE_API_HAS_OWNER",
               "generated full preamble checks the Case owner capability");
    t.contains(gentest::codegen::tpl::case_entry, ".owner = {owner}", "generated Case initializer includes structured owner metadata");
    t.contains(gentest::codegen::tpl::registration_preamble_light, "GENTEST_BENCHMARK_API_VERSION",
               "generated light preamble checks benchmark metadata compatibility");
    t.contains(gentest::codegen::tpl::registration_preamble_full, "GENTEST_BENCHMARK_API_VERSION",
               "generated full preamble checks benchmark metadata compatibility");

    {
        std::vector<TestCaseInfo> cases(2);
        cases[1].tags         = {"fast", "owner=qa"};
        cases[1].requirements = {"REQ-7"};

        const TraitArrays arrays = render_trait_arrays(cases, "empty:{name}", "name={name};count={count};body={body}");
        t.expect(arrays.tag_names.size() == 2, "render_trait_arrays creates tag names");
        t.expect(arrays.req_names.size() == 2, "render_trait_arrays creates requirement names");
        t.contains(arrays.declarations, "empty:kTags_0\n", "render_trait_arrays emits empty tag array");
        t.contains(arrays.declarations, "empty:kReqs_0\n", "render_trait_arrays emits empty requirement array");
        t.contains(arrays.declarations, "name=kTags_1;count=2;body=", "render_trait_arrays emits non-empty tag array");
        t.contains(arrays.declarations, "    \"fast\",\n", "render_trait_arrays renders first tag");
        t.contains(arrays.declarations, "    \"owner=qa\",\n", "render_trait_arrays renders second tag");
        t.contains(arrays.declarations, "name=kReqs_1;count=1;body=", "render_trait_arrays emits non-empty requirement array");
        t.contains(arrays.declarations, "    \"REQ-7\",\n", "render_trait_arrays renders requirement");
    }

    {
        std::vector<TestCaseInfo> cases(2);
        cases[0].display_name = "suite/plain";
        cases[0].filename     = "plain.cpp";
        cases[0].line         = 17;
        cases[0].suite_name   = "suite";

        cases[1].display_name           = "bench/case";
        cases[1].filename               = "bench.cpp";
        cases[1].line                   = 23;
        cases[1].is_benchmark           = true;
        cases[1].is_jitter              = true;
        cases[1].is_baseline            = true;
        cases[1].items_per_call         = 64;
        cases[1].should_skip            = true;
        cases[1].skip_reason            = "why \"quoted\"";
        cases[1].fixture_qualified_name = "fixtures::Shared";
        cases[1].fixture_lifetime       = FixtureLifetime::MemberSuite;
        cases[1].suite_name             = "bench/suite";
        cases[1].owner                  = "team \"qa\"";

        const std::string rendered = render_case_entries(
            cases, {"kTags_0", "kTags_1"}, {"kReqs_0", "kReqs_1"},
            "N={name}|W={wrapper}|F={file}|L={line}|B={is_bench}|J={is_jitter}|BASE={is_baseline}|T={tags}|R={reqs}|SK={skip_reason}"
            "|SS={should_skip}|FX={fixture}|LT={lifetime}|SU={suite}|IPC={items_per_call}|O={owner}\n");
        t.contains(rendered, "N=suite/plain|W=::kCaseInvoke_0|F=plain.cpp|L=17|B=false|J=false|BASE=false",
                   "render_case_entries renders plain case");
        t.contains(rendered,
                   "SK=std::string_view{}|SS=false|FX=std::string_view{}|LT=gentest::FixtureLifetime::None|SU=\"suite\"|IPC=1ULL|O="
                   "std::string_view{}",
                   "render_case_entries renders empty skip and fixture fields");
        t.contains(rendered, "N=bench/case|W=::kCaseInvoke_1|F=bench.cpp|L=23|B=true|J=true|BASE=true",
                   "render_case_entries renders measured flags");
        t.contains(
            rendered,
            R"(SK="why \"quoted\""|SS=true|FX="fixtures::Shared"|LT=gentest::FixtureLifetime::MemberSuite|SU="bench/suite"|IPC=64ULL|O="team \"qa\"")",
            "render_case_entries escapes skip reason and owner while rendering fixture and item-count metadata");
    }

    {
        std::vector<TestCaseInfo> cases(1);
        cases[0].display_name      = "bench/max";
        cases[0].filename          = "bench.cpp";
        cases[0].line              = 42;
        cases[0].is_benchmark      = true;
        cases[0].items_per_call    = std::numeric_limits<std::uint64_t>::max();
        const std::string rendered = render_case_entries(cases, {"kTags_0"}, {"kReqs_0"}, "IPC={items_per_call}\n");
        t.contains(rendered, "IPC=18446744073709551615ULL", "render_case_entries suffixes max uint64 item count");
    }

    {
        std::vector<TestCaseInfo> cases(2);
        cases[1].benchmark.once          = true;
        cases[1].benchmark.supplied_time = true;
        cases[1].benchmark.warmup_epochs = 0;

        const std::string rendered = render_case_entries(cases, {"kTags_0", "kTags_1"}, {"kReqs_0", "kReqs_1"},
                                                         "{benchmark_execution}|{benchmark_time_source}|{benchmark_warmup}\n");
        t.contains(rendered, "gentest::BenchmarkExecution::Calibrated|gentest::BenchmarkTimeSource::Runner|std::nullopt\n",
                   "default metadata retains unspecified warmup");
        t.contains(rendered, "gentest::BenchmarkExecution::Once|gentest::BenchmarkTimeSource::Supplied|std::size_t{0ULL}\n",
                   "once metadata emits public policy types and explicit zero warmup");
    }

    {
        std::vector<FixtureDeclInfo> fixtures;
        fixtures.push_back(FixtureDeclInfo{
            .qualified_name = "demo::LocalFx",
            .scope          = FixtureScope::Local,
        });
        fixtures.push_back(FixtureDeclInfo{
            .qualified_name = "demo::SuiteFx",
            .suite_name     = "suite/path",
            .scope          = FixtureScope::Suite,
        });
        fixtures.push_back(FixtureDeclInfo{
            .qualified_name = "::demo::GlobalFx",
            .scope          = FixtureScope::Global,
        });

        const std::string rendered = render_fixture_registrations(fixtures);
        t.excludes(rendered, "demo::LocalFx", "render_fixture_registrations skips local fixtures");
        t.contains(rendered,
                   "::gentest::detail::register_shared_fixture<::demo::SuiteFx>(::gentest::detail::SharedFixtureScope::Suite, "
                   "\"suite/path\", \"demo::SuiteFx\");",
                   "render_fixture_registrations prefixes suite fixture types");
        t.contains(rendered,
                   "::gentest::detail::register_shared_fixture<::demo::GlobalFx>(::gentest::detail::SharedFixtureScope::Global, "
                   "std::string_view{}, \"::demo::GlobalFx\");",
                   "render_fixture_registrations preserves leading global qualifiers");
    }

    {
        const std::string free_test_tpl          = "FREE_TEST {w}\n{invoke}\n";
        const std::string free_tpl               = "FREE {w}\n{invoke}\n";
        const std::string free_fixtures_test_tpl = "FREE_FIX {w}\n{decls}{inits}{setup_flags}{setup}{teardown}{invoke}\n";
        const std::string free_fixtures_tpl = "FREE_FIX {w}\n{decls}{inits}{setup_flags}{setup}{teardown}{invoke}\nBENCH\n{bench_decls}"
                                              "{bench_setup_flags}{bench_inits}{bench_setup}{bench_teardown}{bench_invoke}\n";
        const std::string ephemeral_tpl     = "EPHEMERAL {w}\n{fixture}\n{invoke}\n{bench_invoke}\n";
        const std::string stateful_tpl      = "STATEFUL {w}\n{fixture}\n{invoke}\n";
        const WrapperTemplates templates{
            .free_test              = free_test_tpl,
            .free                   = free_tpl,
            .free_fixtures          = free_fixtures_test_tpl,
            .free_fixtures_measured = free_fixtures_tpl,
            .ephemeral              = ephemeral_tpl,
            .stateful               = stateful_tpl,
        };

        std::vector<TestCaseInfo> cases;

        TestCaseInfo free_case;
        free_case.qualified_name  = "alpha::beta::plain_free";
        free_case.namespace_parts = {"alpha", "beta"};
        cases.push_back(free_case);

        TestCaseInfo value_case;
        value_case.qualified_name = "math::sum";
        value_case.call_arguments = "1, 2";
        value_case.returns_value  = true;
        cases.push_back(value_case);

        TestCaseInfo free_fixture_case;
        free_fixture_case.qualified_name = "fx::invoke";
        free_fixture_case.returns_value  = true;
        free_fixture_case.free_fixtures  = {
            FreeFixtureUse{.type_name = "fx::LocalFx", .scope = FixtureScope::Local},
            FreeFixtureUse{.type_name = "fx::SuiteFx", .scope = FixtureScope::Suite, .suite_name = "suite/path"},
            FreeFixtureUse{.type_name = "fx::GlobalFx", .scope = FixtureScope::Global},
        };
        free_fixture_case.free_call_args = {
            FreeCallArg{.kind = FreeCallArgKind::Fixture, .fixture_index = 0},
            FreeCallArg{.kind = FreeCallArgKind::Value, .value_expression = "7"},
            FreeCallArg{.kind = FreeCallArgKind::Fixture, .fixture_index = 1},
            FreeCallArg{.kind = FreeCallArgKind::Fixture, .fixture_index = 2},
        };
        cases.push_back(free_fixture_case);

        TestCaseInfo member_ephemeral;
        member_ephemeral.qualified_name         = "fixture::EphemeralFx::run";
        member_ephemeral.fixture_qualified_name = "fixture::EphemeralFx";
        member_ephemeral.fixture_lifetime       = FixtureLifetime::MemberEphemeral;
        cases.push_back(member_ephemeral);

        TestCaseInfo member_shared;
        member_shared.qualified_name         = "fixture::SharedFx::run";
        member_shared.fixture_qualified_name = "fixture::SharedFx";
        member_shared.fixture_lifetime       = FixtureLifetime::MemberSuite;
        member_shared.returns_value          = true;
        cases.push_back(member_shared);

        TestCaseInfo member_ephemeral_with_fixtures;
        member_ephemeral_with_fixtures.qualified_name         = "fixture::TemplatedFx::go";
        member_ephemeral_with_fixtures.fixture_qualified_name = "fixture::TemplatedFx";
        member_ephemeral_with_fixtures.fixture_lifetime       = FixtureLifetime::MemberEphemeral;
        member_ephemeral_with_fixtures.is_function_template   = true;
        member_ephemeral_with_fixtures.returns_value          = true;
        member_ephemeral_with_fixtures.free_fixtures  = {FreeFixtureUse{.type_name = "extras::LocalFx", .scope = FixtureScope::Local}};
        member_ephemeral_with_fixtures.free_call_args = {
            FreeCallArg{.kind = FreeCallArgKind::Fixture, .fixture_index = 0},
            FreeCallArg{.kind = FreeCallArgKind::Value, .value_expression = "42"},
        };
        cases.push_back(member_ephemeral_with_fixtures);

        TestCaseInfo member_shared_with_fixtures;
        member_shared_with_fixtures.qualified_name         = "fixture::SharedWithFx::go";
        member_shared_with_fixtures.fixture_qualified_name = "fixture::SharedWithFx";
        member_shared_with_fixtures.fixture_lifetime       = FixtureLifetime::MemberGlobal;
        member_shared_with_fixtures.free_fixtures          = {
            FreeFixtureUse{.type_name = "extras::SuiteFx", .scope = FixtureScope::Suite, .suite_name = "shared/suite"}};
        member_shared_with_fixtures.free_call_args = {FreeCallArg{.kind = FreeCallArgKind::Fixture, .fixture_index = 0}};
        cases.push_back(member_shared_with_fixtures);

        const std::string rendered = render_wrappers(cases, templates);
        t.contains(rendered, "FREE_TEST kCaseInvoke_0\nstatic_cast<void>(::alpha::beta::plain_free());",
                   "render_wrappers emits direct free test wrappers");
        t.contains(rendered, "static_cast<void>(::gentest_lookup_helper_1());",
                   "render_wrappers preserves return values for parameterized free cases");
        t.contains(rendered, "return ::math::sum(1, 2);", "render_wrappers forwards plain call arguments inside helpers");
        t.contains(rendered, "if (!gentest_init_fixture(fx0_, \"fx::LocalFx\")) return;",
                   "render_wrappers initializes local free fixtures");
        t.contains(rendered,
                   "if (!gentest_init_shared_fixture(fx1_, ::gentest::detail::SharedFixtureScope::Suite, \"suite/path\", \"fx::SuiteFx\")) "
                   "return;",
                   "render_wrappers initializes suite free fixtures");
        t.contains(rendered,
                   "if (!gentest_init_shared_fixture(fx2_, ::gentest::detail::SharedFixtureScope::Global, std::string_view{}, "
                   "\"fx::GlobalFx\")) return;",
                   "render_wrappers initializes global free fixtures");
        t.contains(rendered,
                   "return ::fx::invoke(static_cast<decltype(fx0)&&>(fx0), 7, static_cast<decltype(fx1)&&>(fx1), "
                   "static_cast<decltype(fx2)&&>(fx2));",
                   "render_wrappers forwards fixture-bound helper arguments");
        t.contains(rendered, "EPHEMERAL kCaseInvoke_3\nfixture::EphemeralFx\nstatic_cast<void>(::gentest_lookup_helper_3(fx_.ref()));",
                   "render_wrappers emits plain ephemeral member wrapper content");
        t.contains(rendered, "static_cast<void>(::gentest_lookup_helper_4(*fx_));",
                   "render_wrappers preserves return values for shared members");
        t.excludes(rendered, "__gentest", "render_wrappers emits no reserved double-underscore identifiers");
        t.contains(rendered, "static_cast<decltype(self)&&>(self).template go(static_cast<decltype(fx0)&&>(fx0), 42)",
                   "render_wrappers emits templated member helper calls");
        t.contains(rendered, R"(gentest_record_fixture_failure("fixture::SharedWithFx", "instance missing");)",
                   "render_wrappers reports missing shared member fixtures");
        t.contains(rendered, "static thread_local BenchState bench_state{};", "render_wrappers emits measured bench state");
    }

    if (t.failures != 0) {
        std::cerr << "Total failures: " << t.failures << "\n";
        return 1;
    }
    return 0;
}
