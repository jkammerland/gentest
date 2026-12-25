#include "shared_fixture_setup_failure_noexceptions.hpp"

#include <cstdio>

namespace regressions::shared_setup_failure_noexceptions {

namespace {

void report_body() {
    (void)std::fputs("shared-setup-failure-noexc-body-ran\n", stderr);
    (void)std::fflush(stderr);
}

} // namespace

void BadFx::setUp() { gentest::asserts::EXPECT_TRUE(false, "intentional shared setup failure"); }

void only_bad(BadFx &) { report_body(); }
void bad_first(BadFx &, GoodFx &) { report_body(); }
void bad_second(GoodFx &, BadFx &) { report_body(); }

gentest::awaitable<void> async_bad_after_local(LocalFx &, BadFx &) {
    report_body();
    co_await gentest::async::yield();
}

void bench_bad_second(GoodFx &, BadFx &) { report_body(); }
void jitter_bad_second(GoodFx &, BadFx &) { report_body(); }

} // namespace regressions::shared_setup_failure_noexceptions
