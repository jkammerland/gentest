#pragma once

#include "gentest/attributes.h"
#include "gentest/fixture.h"

#if GENTEST_BAZEL_HEADER_TEST != 1
#error "Both discovery and compilation need the suite's defines"
#endif

namespace downstream {

struct [[using gentest: fixture(suite)]] SuiteFixture : gentest::FixtureSetup {
    void setUp() override { value = 7; }
    int  value = 0;
};

struct [[using gentest: fixture(global)]] GlobalFixture : gentest::FixtureSetup {
    void setUp() override { value = 11; }
    int  value = 0;
};

[[using gentest: test("downstream/bazel/test")]] void             downstream_test(SuiteFixture &suite_fx, GlobalFixture &global_fx);
[[using gentest: test("downstream/bazel/mock")]] void             downstream_mock();
[[using gentest: test("death/exit"), death]] void                 fatal_input();
[[using gentest: test("death/skip"), death]] void                 skipped_input();
[[using gentest: test("downstream/bazel/log_sink")]] void         downstream_log_sink();
[[using gentest: bench("downstream/bazel/bench"), baseline]] void downstream_bench(SuiteFixture &suite_fx);
[[using gentest: jitter("downstream/bazel/jitter")]] void         downstream_jitter(GlobalFixture &global_fx);

} // namespace downstream
