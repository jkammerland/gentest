#pragma once

#include "gentest/runner.h"

#include <cstdio>

namespace regressions::async_local_teardown_noexceptions {

extern gentest::async::manual_event first_waiting;
extern gentest::async::manual_event release_first;
extern gentest::async::manual_event keep_second_suspended;
extern gentest::async::manual_event plain_waiting;
extern gentest::async::manual_event release_plain;
extern gentest::async::manual_event keep_fixture_suspended;

struct SkipSetup : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        gentest::skip("runtime skip in setup");
    }
};

[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/escaped_exception")]]
gentest::awaitable<void> escaped_exception();
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip_body")]]
gentest::awaitable<void> skip_body();
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip_setup")]]
gentest::awaitable<void> skip_setup(SkipSetup &);

struct LocalFx : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> setUp() override { co_await gentest::async::yield(); }
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        (void)std::fputs("async-local-fixture-teardown-noexc-marker\n", stderr);
        (void)std::fflush(stderr);
    }
};
struct FirstInterleavedFx : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> setUp() override { co_await gentest::async::yield(); }
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        (void)std::fputs("async-local-fixture-teardown-noexc-first-marker\n", stderr);
        (void)std::fflush(stderr);
    }
};
struct SecondInterleavedFx : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> setUp() override { co_await gentest::async::yield(); }
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        (void)std::fputs("async-local-fixture-teardown-noexc-second-marker\n", stderr);
        (void)std::fflush(stderr);
    }
};

[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/fatal_assert")]]
gentest::awaitable<void> fatal_assert(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/interleaved/00_first_fatal")]]
gentest::awaitable<void> interleaved_first_fatal(FirstInterleavedFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/interleaved/01_second_holds_hook")]]
gentest::awaitable<void> interleaved_second_holds_hook(SecondInterleavedFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/plain_interleaved/00_plain_fatal")]]
gentest::awaitable<void> plain_interleaved_fatal();
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/plain_interleaved/01_fixture_holds_hook")]]
gentest::awaitable<void> plain_interleaved_fixture_holds_hook(SecondInterleavedFx &);

} // namespace regressions::async_local_teardown_noexceptions
