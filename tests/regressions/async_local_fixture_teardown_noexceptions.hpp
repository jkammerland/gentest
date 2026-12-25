#pragma once

#include "gentest/runner.h"
#include "public/gentest_header_suite_mocks.hpp"

#include <cstdio>
#include <memory>
#include <string>

namespace regressions::async_local_teardown_noexceptions {

extern gentest::async::manual_event first_waiting;
extern gentest::async::manual_event release_first;
extern gentest::async::manual_event keep_second_suspended;
extern gentest::async::manual_event plain_waiting;
extern gentest::async::manual_event release_plain;
extern gentest::async::manual_event keep_fixture_suspended;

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

// Destroyed with its coroutine unless that coroutine is the one that skipped.
struct NoteDestruction {
    ~NoteDestruction() {
        (void)std::fputs("async-noexc-caller-local-destroyed\n", stderr);
        (void)std::fflush(stderr);
    }
};
struct SkipsInAsyncSetup : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override {
        const auto reason = std::make_unique<std::string>("skip reason from an async local setUp");
        co_await gentest::async::yield();
        gentest::skip(*reason);
    }
};
struct SkipsInSetup : gentest::FixtureSetup {
    void setUp() override { gentest::skip("skip reason from a synchronous local setUp"); }
};
// Expects a call that a skipped body never makes.
struct ExpectsCall : gentest::FixtureSetup {
    gentest::mock<mocking::Calculator> calculator;
    void                               setUp() override { gentest::expect(calculator, &mocking::Calculator::reset).times(1); }
};
struct [[using gentest: fixture(suite)]] SharedSkipsInAsyncSetup : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override {
        const auto reason = std::make_unique<std::string>("skip reason from an async shared setUp");
        co_await gentest::async::yield();
        gentest::skip(*reason);
    }
};
struct [[using gentest: fixture(suite)]] SharedSkipsWithMock : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override;
};

// An exception that leaves a coroutine built without exceptions.
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/before_suspension")]]
gentest::awaitable<void> skip_before_suspension(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/after_yield")]]
gentest::awaitable<void> skip_after_yield(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/after_timer")]]
gentest::awaitable<void> skip_after_timer(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/in_child")]]
gentest::awaitable<void> skip_in_child(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/after_child")]]
gentest::awaitable<void> skip_after_child(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/in_when_all")]]
gentest::awaitable<void> skip_in_when_all(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/in_foreign_task")]]
gentest::awaitable<void> skip_in_foreign_task(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/in_async_setup")]]
gentest::awaitable<void> skip_in_async_setup(SkipsInAsyncSetup &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip/in_setup")]]
gentest::awaitable<void> skip_in_setup(SkipsInSetup &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip_with_mock/held_by_caller")]]
gentest::awaitable<void> skip_with_mock_in_caller();
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/skip_with_mock/held_by_fixture")]]
gentest::awaitable<void> skip_with_mock_in_fixture(ExpectsCall &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/escape/std_exception")]]
gentest::awaitable<void> escaping_std_exception(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/escape/unknown_exception")]]
gentest::awaitable<void> escaping_unknown_exception(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/escape/foreign_task")]]
gentest::awaitable<void> escaping_foreign_task(LocalFx &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/shared_skip/in_async_setup")]]
void shared_skip_in_async_setup(SharedSkipsInAsyncSetup &);
[[using gentest: test("regressions/async_local_fixture_teardown_noexceptions/shared_skip_with_mock/held_by_caller")]]
void shared_skip_with_mock(SharedSkipsWithMock &);

} // namespace regressions::async_local_teardown_noexceptions
