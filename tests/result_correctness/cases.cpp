#include "cases.hpp"

#include "gentest/benchmark.h"

#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <limits>
#include <stdexcept>
#include <string_view>
#include <variant>

namespace result_correctness {

void AbortingSetup::setUp() { std::abort(); }
void FailingTeardown::tearDown() { gentest::expect(false, "teardown failure retains precedence"); }
void AbortingTeardown::tearDown() { std::abort(); }
void pass() {}
void runtime_skip() { gentest::skip("runtime skip"); }
void static_skip() { gentest::fail("static skip body must not run"); }

void failure_then_skip() {
    gentest::expect(false, "failure retains precedence");
    gentest::skip("skip after failure");
}

void skip_with_teardown_failure(FailingTeardown &) { gentest::skip("skip before teardown failure"); }

void ExpectingFixture::setUp() { gentest::expect(calculator, &mocking::Calculator::reset).times(1); }

void VerifyingTeardown::setUp() {
    calculator.emplace();
    gentest::expect(*calculator, &mocking::Calculator::reset).times(1);
}

void VerifyingTeardown::tearDown() { calculator.reset(); }

void skip_with_unmet_expectation() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    gentest::skip("unmet expectation");
}

void skip_with_unmet_fixture(ExpectingFixture &) { gentest::skip("unmet expectation"); }
void skip_with_unmet_teardown(VerifyingTeardown &) { gentest::skip("unmet expectation"); }

gentest::awaitable<void> async_skip_with_unmet_expectation() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    co_await gentest::async::yield();
    gentest::skip("unmet expectation");
}

gentest::awaitable<void> async_skip_with_unmet_fixture(ExpectingFixture &) {
    co_await gentest::async::yield();
    gentest::skip("unmet expectation");
}

gentest::awaitable<void> async_joined_skips_with_unmet_expectations() {
    (void)co_await gentest::async::when_all(async_skip_with_unmet_expectation(), async_skip_with_unmet_expectation());
}

namespace {

auto succeed() -> gentest::awaitable<int> { co_return 42; }

auto fail_input(std::string_view message) -> gentest::awaitable<> {
    gentest::fail(message);
    co_return;
}

auto skip_input() -> gentest::awaitable<> {
    gentest::skip("unavailable");
    co_return;
}

auto throw_input() -> gentest::awaitable<> {
    throw std::runtime_error("ordinary losing exception");
    co_return;
}

} // namespace

gentest::awaitable<void> async_failure_after_winner() {
    auto result = co_await gentest::async::when_any(succeed(), fail_input("lost race"));
    gentest::expect_eq(std::get<0>(result), 42, "first value wins");
    gentest::log("received winning value");
}

gentest::awaitable<void> async_failure_after_skip() { (void)co_await gentest::async::when_all(skip_input(), fail_input("after skip")); }

gentest::awaitable<void> async_joined_failures() { (void)co_await gentest::async::when_all(fail_input("first"), fail_input("second")); }

gentest::awaitable<void> async_losing_exception() {
    auto result = co_await gentest::async::when_any(succeed(), throw_input());
    gentest::expect_eq(std::get<0>(result), 42, "ordinary losing exception leaves the winner unchanged");
}

// Dropping the promise blocks the test, whatever application errors it handles.
gentest::awaitable<void> async_blocked_despite_handler() {
    auto abandoned = gentest::async::promise<int>{}.get_future();
    try {
        (void)co_await abandoned;
    } catch (const std::exception &) { gentest::log("handled an application error"); }
}

// A wait with its own stop token still ends at a deadline or when it loses a race.
gentest::awaitable<void> async_explicit_token_keeps_deadline() {
    using namespace gentest::async;
    using namespace std::chrono_literals;
    event<int>       replies;
    std::stop_source application;

    const auto bounded = co_await wait_for(replies.wait("reply", application.get_token()), 1ms);
    gentest::expect(bounded.timed_out(), "deadline ends the wait");
    // Its source may be gone by then. Only an empty token shields a wait.
    const auto orphaned = std::stop_source{}.get_token();
    const auto expired  = co_await wait_for(replies.wait("reply", orphaned), 1ms);
    gentest::expect(expired.timed_out(), "deadline ends a wait whose stop source is gone");
    const auto race = co_await when_any(replies.wait("reply", application.get_token()), sleep_for(1ms));
    gentest::expect_eq(race.index(), std::size_t{1}, "timer wins the race");

    // The token itself still cancels the wait.
    bool       cancelled = false;
    const auto waiter    = [&]() -> gentest::awaitable<> {
        try {
            (void)co_await replies.wait("reply", application.get_token());
        } catch (const operation_cancelled &) { cancelled = true; }
    };
    const auto stopper = [&]() -> gentest::awaitable<> {
        co_await yield();
        application.request_stop();
    };
    co_await when_all(waiter(), stopper());
    gentest::expect(cancelled, "stop token cancels the wait");
}

// Cleanup with an empty token finishes after its coroutine was cancelled.
gentest::awaitable<void> async_empty_token_shields_wait() {
    using namespace gentest::async;
    using namespace std::chrono_literals;
    event<int> started;
    bool       cancelled = false;
    bool       cleaned   = false;
    const auto work      = [&]() -> gentest::awaitable<> {
        started.set("work", 1);
        try {
            co_await sleep_for(1h);
        } catch (const operation_cancelled &) { cancelled = true; }
        co_await sleep_for(1ms, std::stop_token{});
        cleaned = true;
    };
    const auto race = co_await when_any(work(), started.wait("work"));
    gentest::expect_eq(race.index(), std::size_t{1}, "the running work loses the race");
    gentest::expect(cancelled, "losing cancels the work");
    gentest::expect(cleaned, "cleanup finished after cancellation");
}

gentest::awaitable<void> async_moved_waits_are_reported() {
    using namespace gentest::async;
    using namespace std::chrono_literals;
    promise<int> source;
    auto         future = source.get_future();
    auto         first  = future.wait("value");
    auto         timed  = wait_for(sleep_for(1ms), 1h);
    event<int>   replies;
    auto         reply  = replies.wait("reply");
    auto         second = std::move(first);
    auto         other  = std::move(timed);
    auto         third  = std::move(reply);
    source.set_value(42);
    replies.set("reply", 7);

    unsigned reported = 0;
    // NOLINTBEGIN(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    try {
        (void)co_await first;
    } catch (const std::logic_error &) { ++reported; }
    try {
        (void)co_await timed;
    } catch (const std::logic_error &) { ++reported; }
    try {
        (void)co_await reply;
    } catch (const std::logic_error &) { ++reported; }
    // NOLINTEND(bugprone-use-after-move,clang-analyzer-cplusplus.Move)
    gentest::expect_eq(reported, 3U, "moved-from waits throw");
    gentest::expect_eq(co_await second, 42, "the moved wait works");
    gentest::expect((co_await other).ready(), "the moved deadline works");
    gentest::expect_eq(co_await third, 7, "the moved event wait works");
}

gentest::awaitable<void> async_caught_failure() {
    try {
        (void)co_await gentest::async::when_any(fail_input("caught"), succeed());
    } catch (const gentest::failure &error) {
        gentest::expect_eq(std::string_view(error.what()), "caught", "selected failure keeps its message");
        co_return;
    }

    gentest::fail("expected the selected failure");
}

void skip_with_wrong_argument() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::compute).times(1).with(1, 1).returns(7);
    (void)calculator.compute(2, 1);
    gentest::skip("wrong argument");
}

void swallowed_skip_with_unmet_expectation() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    try {
        gentest::skip("swallowed");
    } catch (...) { gentest::log("the case continues"); }
}

void swallowed_skip_during_mock_destruction() {
    try {
        [[maybe_unused]] auto              context = gentest::diagnostic_context("before the catch");
        gentest::mock<mocking::Calculator> calculator;
        gentest::expect(calculator, &mocking::Calculator::reset).times(1);
        gentest::skip("swallowed");
    } catch (...) { gentest::log("the case continues"); }
}

gentest::awaitable<void> async_swallowed_skip_during_mock_destruction() {
    co_await gentest::async::yield();
    swallowed_skip_during_mock_destruction();
}

void swallowed_skip_before_another_skip_request() {
    swallowed_skip_during_mock_destruction();
    gentest::skip("second skip");
}

void saved_skip_before_another_skip_request() {
    std::exception_ptr saved;
    try {
        skip_with_unmet_expectation();
    } catch (...) { saved = std::current_exception(); }

    gentest::skip("second skip");
}

gentest::awaitable<void> swallowed_joined_skips() {
    try {
        co_await async_joined_skips_with_unmet_expectations();
    } catch (...) { gentest::log("the case continues after joining"); }
}

gentest::awaitable<void> async_joined_swallowed_skip(bool swallow_first) {
    auto skipped   = async_skip_with_unmet_expectation();
    auto swallowed = async_swallowed_skip_during_mock_destruction();
    if (swallow_first)
        (void)co_await gentest::async::when_all(swallowed, skipped);
    else
        (void)co_await gentest::async::when_all(skipped, swallowed);
}

void swallowed_skip_death() {
    swallowed_skip_during_mock_destruction();
    std::_Exit(23);
}

void skip_with_unmet_expectation_death() { skip_with_unmet_expectation(); }

void failure_before_skip_death() {
    gentest::expect(false, "earlier hard failure");
    skip_with_unmet_expectation();
}

gentest::awaitable<> ThrowAfterSwallowedSkip::setUp() {
    co_await async_swallowed_skip_during_mock_destruction();
    throw std::runtime_error("later setup error");
}

void swallowed_skip_then_setup_error(ThrowAfterSwallowedSkip &) { gentest::log("body ran after setup failure"); }

void                 SwallowInSetup::setUp() { swallowed_skip_during_mock_destruction(); }
gentest::awaitable<> SwallowInAsyncSetup::setUp() { co_await async_swallowed_skip_during_mock_destruction(); }

void swallowed_skip_in_setup(SwallowInSetup &) { gentest::log("body ran after setup failure"); }
void swallowed_skip_in_async_setup(SwallowInAsyncSetup &) { gentest::log("body ran after setup failure"); }

int exiting_factory() {
    (void)std::fputs("input factory exited\n", stderr);
    std::_Exit(23);
}

DeathInput::operator int() const {
    (void)std::fputs("input conversion exited\n", stderr);
    std::_Exit(23);
}

void                     default_factory(int) {}
void                     explicit_factory(int) {}
void                     implicit_conversion(int) {}
gentest::awaitable<void> async_default_factory(int) { co_return; }
gentest::awaitable<void> async_conversion(int) { co_return; }

ReturningInput::~ReturningInput() { std::_Exit(23); }
void                     return_with_input(const ReturningInput &) {}
gentest::awaitable<void> async_return_with_input(const ReturningInput &) { co_await gentest::async::yield(); }
void                     returns_normally(int) {}
void                     entered_with_input(int value, unsigned size) {
    if (value == 17 && size == sizeof(value))
        std::_Exit(23);
}

inline namespace binding {
void bound_default(bool matches, const Input &input) {
    const bool exact = input.value == 8 && input.precise == 0x1.0000000000001p0 && input.converted == 7 &&
                       ::binding_values::conversions == 1 && std::string_view(input.bytes, 4) == std::string_view("\001f\000x", 4);
    if (exact == matches)
        std::_Exit(23);
}
} // namespace binding

void body_death() { std::_Exit(23); }
void body_death_77() { std::_Exit(77); }
void runtime_skip_death() { gentest::skip("intentional death-case skip"); }
void setup_death(AbortingSetup &) { std::_Exit(23); }
void teardown_death(AbortingTeardown &) {}

gentest::awaitable<void> async_death() {
    co_await gentest::async::yield();
    std::_Exit(23);
}

void approx_special_values() {
    using gentest::approx::Approx;
    const auto inf = std::numeric_limits<long double>::infinity();
    const auto nan = std::numeric_limits<long double>::quiet_NaN();
    const auto max = std::numeric_limits<long double>::max();

    // Special operands are independent of either tolerance and operand order.
    for (const auto value : {0.0L, -0.0L, 1.0L, -1.0L, inf, -inf}) {
        gentest::expect(value == Approx(value));
        gentest::expect(Approx(value).abs(0) == value);
    }
    for (const auto value : {0.0L, 1.0L, inf, -inf, nan}) {
        gentest::expect(value != Approx(nan).abs(inf).rel(inf));
        gentest::expect(Approx(value).abs(inf).rel(inf) != nan);
    }
    for (const auto value : {inf, -inf}) {
        gentest::expect(value != Approx(1).rel(100));
        gentest::expect(Approx(value).abs(inf) != 1);
    }
    gentest::expect(inf != Approx(-inf).rel(inf));
    gentest::expect(0.0L == Approx(-0.0L));
    gentest::expect(1.0L != Approx(1.01L));
    gentest::expect(1.25L == Approx(1).abs(-0.25L));
    gentest::expect(2.0L == Approx(1).rel(-50));

    // Decimal percentages include the boundary but exclude its next neighbour.
    for (const auto percent : {5.0L, 10.0L}) {
        const auto boundary = 100.0L - percent;
        gentest::expect(boundary == Approx(100).rel(percent));
        gentest::expect(Approx(boundary).rel(percent) == 100.0L);
        gentest::expect(std::nextafter(boundary, 100.0L) == Approx(100).rel(percent));
        gentest::expect(std::nextafter(boundary, 0.0L) != Approx(100).rel(percent));
    }

    gentest::expect(max != Approx(-max).rel(150));
    gentest::expect(max == Approx(-max).rel(200));
}

void late_mock(int operation) {
    gentest::mock<mocking::Calculator> clock;
    auto                               expectation = gentest::expect(clock, &mocking::Calculator::compute);
    expectation.times(1).with(1, 1).returns(7);
    gentest::expect_eq(clock.compute(1, 1), 7);

    // Each path must diagnose the rejected operation while retaining its state.
    switch (operation) {
    case 0: gentest::expect(clock, &mocking::Calculator::compute).times(1).returns(8); break;
    case 1: expectation.times(2); break;
    case 2: expectation.with(2, 2); break;
    case 3: expectation.where_args(gentest::match::Any(), gentest::match::Any()); break;
    case 4: expectation.where_call([](int, int) { return true; }); break;
    case 5: expectation.returns(8); break;
    case 6: expectation.invokes([](int, int) { return 8; }); break;
    case 7: expectation.allow_more(); break;
    case 8: gentest::make_nice(clock); break;
    default: gentest::fail("unsupported late-mock probe operation");
    }
}

void bench_unmet_mock() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
}

void jitter_unmet_mock() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
}

void bench_require_unwinds_mock() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    gentest::require(false, "bench require unwinds mock");
}

void bench_late_unmet_mock() {
    // With one calibration call and one warmup call, fail in the first measured epoch.
    static std::size_t                 calls = 0;
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    if (++calls < 3)
        calculator.reset();
}

void bench_satisfied_mock() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    calculator.reset();
}

} // namespace result_correctness

namespace measured_outcomes {

void LateFailure::failOnThirdCall() {
    if (++calls == 3) {
        gentest::fail("");
    }
}

void calibrated_empty(LateFailure &fixture) { fixture.failOnThirdCall(); }
void jitter_empty(LateFailure &fixture) { fixture.failOnThirdCall(); }

void supplied_ok() { gentest::setBenchmarkDuration(std::chrono::milliseconds{5}, 5); }

void supplied_empty() {
    supplied_ok();
    gentest::fail("");
}

namespace {
template <class Policy> void put(int value) {
    gentest::mock<mocking::TraitSink<Policy>> sink;
    EXPECT_CALL(sink, put).with(10);
    static_cast<mocking::TraitSink<Policy> &>(sink).put(value);
}
} // namespace

void bench_noexcept_mismatch() { put<noexcept_policy::NoThrow>(11); }
void jitter_noexcept_mismatch() { put<noexcept_policy::NoThrow>(11); }
void ordinary_mismatch() { put<noexcept_policy::Throw>(11); }
void swallowed_skip() { result_correctness::swallowed_skip_during_mock_destruction(); }
void noexcept_match() { put<noexcept_policy::NoThrow>(10); }

void DeferredMismatch::mismatchOnFourthCall(bool skip_after) {
    if (++calls != 4)
        return;

    put<noexcept_policy::NoThrow>(11);
    if (skip_after)
        gentest::skip("skip after mismatch");
}

void DeferredMismatch::tearDown() {
    const auto snapshot = gentest::currentMeasurement();
    gentest::record_property("attempted_calls", calls);
    gentest::record_property("completed_samples", snapshot ? snapshot->primary.statistics.count : 0);
}

void bench_deferred(DeferredMismatch &fixture, bool skip_after) { fixture.mismatchOnFourthCall(skip_after); }
void jitter_deferred(DeferredMismatch &fixture, bool skip_after) { fixture.mismatchOnFourthCall(skip_after); }

namespace {
void run_several(SeveralFailures &fixture, unsigned phases) {
    fixture.phases = phases;
    gentest::log("call message");
    if ((phases & 1U) != 0) {
        // The failed check ends the timed call, and the mock then reports its unmet expectation.
        gentest::mock<mocking::Calculator> calculator;
        gentest::expect(calculator, &mocking::Calculator::reset).times(1);
        gentest::expect(false, "first call failure");
    }
}
} // namespace

void SeveralFailures::tearDown() {
    gentest::log("teardown message");
    if ((phases & 2U) != 0) {
        gentest::expect(false, "first teardown failure");
        gentest::expect(false, "second teardown failure");
    }
}

void bench_several(SeveralFailures &fixture, unsigned phases) { run_several(fixture, phases); }
void jitter_several(SeveralFailures &fixture, unsigned phases) { run_several(fixture, phases); }

namespace {
void run_expected_failure(ExpectedFailure &fixture, int phase) {
    fixture.phase = phase;
    gentest::expect(phase != 1, "known call failure");
}
} // namespace

void ExpectedFailure::setUp() { gentest::xfail("BUG-123"); }
void ExpectedFailure::tearDown() { gentest::expect(phase != 2, "known teardown failure"); }

void ExpectedFailureThenSkip::setUp() {
    gentest::xfail("BUG-123");
    gentest::skip("not on this machine");
}

void bench_xfail(ExpectedFailure &fixture, int phase) { run_expected_failure(fixture, phase); }
void jitter_xfail(ExpectedFailure &fixture, int phase) { run_expected_failure(fixture, phase); }

void bench_xfail_in_call(bool fails) {
    gentest::xfail("BUG-456");
    gentest::expect(!fails, "known call failure");
}

void bench_xfail_then_skip(ExpectedFailureThenSkip &) {}

} // namespace measured_outcomes
