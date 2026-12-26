#pragma once

#include "gentest/benchmark.h"
#include "gentest/runner.h"

namespace regressions::shared_setup_failure_noexceptions {

struct LocalFx {};

struct [[using gentest: fixture(suite)]] GoodFx {};

struct [[using gentest: fixture(suite)]] BadFx : gentest::FixtureSetup {
    void setUp() override;
};

// The position of the unavailable fixture must not change the outcome.
[[using gentest: test("sync/only_bad")]] void                             only_bad(BadFx &);
[[using gentest: test("sync/bad_first")]] void                            bad_first(BadFx &, GoodFx &);
[[using gentest: test("sync/bad_second")]] void                           bad_second(GoodFx &, BadFx &);
[[using gentest: test("async/bad_after_local")]] gentest::awaitable<void> async_bad_after_local(LocalFx &, BadFx &);
[[using gentest: bench("measured/bench_bad_second")]] void                bench_bad_second(GoodFx &, BadFx &);
[[using gentest: jitter("measured/jitter_bad_second")]] void              jitter_bad_second(GoodFx &, BadFx &);

} // namespace regressions::shared_setup_failure_noexceptions
