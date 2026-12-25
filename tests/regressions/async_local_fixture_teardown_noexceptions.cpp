#include "async_local_fixture_teardown_noexceptions.hpp"

#include "throw_with_exceptions.hpp"

#include <chrono>

using namespace gentest::asserts;

namespace regressions::async_local_teardown_noexceptions {

gentest::async::manual_event first_waiting;
gentest::async::manual_event release_first;
gentest::async::manual_event keep_second_suspended;
gentest::async::manual_event plain_waiting;
gentest::async::manual_event release_plain;
gentest::async::manual_event keep_fixture_suspended;

gentest::awaitable<void> fatal_assert(LocalFx &) {
    co_await gentest::async::yield();
    ASSERT_TRUE(false, "intentional async fatal assert in no-exception mode");
}

gentest::awaitable<void> interleaved_first_fatal(FirstInterleavedFx &) {
    release_first.reset_all();
    keep_second_suspended.reset_all();
    first_waiting.set("first interleaved case suspended");
    co_await release_first.wait("second interleaved case released first");
    ASSERT_TRUE(false, "intentional interleaved async fatal assert in no-exception mode");
}

gentest::awaitable<void> interleaved_second_holds_hook(SecondInterleavedFx &) {
    co_await first_waiting.wait("first interleaved case suspended");
    release_first.set("second interleaved case released first");
    co_await keep_second_suspended.wait("second case intentionally stays suspended");
}

gentest::awaitable<void> plain_interleaved_fatal() {
    release_plain.reset_all();
    keep_fixture_suspended.reset_all();
    plain_waiting.set("plain interleaved case suspended");
    co_await release_plain.wait("fixture case released plain fatal case");
    ASSERT_TRUE(false, "intentional plain async fatal assert in no-exception mode");
}

gentest::awaitable<void> plain_interleaved_fixture_holds_hook(SecondInterleavedFx &) {
    co_await plain_waiting.wait("plain interleaved case suspended");
    release_plain.set("fixture case released plain fatal case");
    co_await keep_fixture_suspended.wait("fixture case intentionally stays suspended");
}

gentest::awaitable<void> skip_before_suspension(LocalFx &) {
    gentest::skip("skip reason before suspension");
    co_return;
}

gentest::awaitable<void> skip_after_yield(LocalFx &) {
    const auto reason = std::make_unique<std::string>("skip reason after a yield");
    co_await gentest::async::yield();
    gentest::skip(*reason);
}

gentest::awaitable<void> skip_after_timer(LocalFx &) {
    const auto reason = std::make_unique<std::string>("skip reason after a timer");
    co_await gentest::async::sleep_for(std::chrono::milliseconds(1));
    gentest::skip(*reason);
}

namespace {
gentest::awaitable<void> skipping_child(std::string reason) {
    co_await gentest::async::yield();
    gentest::skip(reason);
}

gentest::awaitable<void> yielding_child() { co_await gentest::async::yield(); }

test_support::ForeignTask finished_foreign_task() { co_return; }

// Its last suspension point is stale when it skips, as in any coroutine built without exceptions.
test_support::ForeignTask skipping_foreign_task(std::string reason) {
    co_await finished_foreign_task();
    gentest::skip(reason);
}
} // namespace

gentest::awaitable<void> skip_in_child(LocalFx &) {
    const NoteDestruction caller;
    co_await skipping_child("skip reason from a child coroutine that is too long to store inline");
    gentest::fail("a skipped child returned to its caller");
}

gentest::awaitable<void> skip_after_child(LocalFx &) {
    const auto reason = std::make_unique<std::string>("skip reason after a finished child");
    co_await yielding_child();
    gentest::skip(*reason);
}

gentest::awaitable<void> skip_in_when_all(LocalFx &) {
    const NoteDestruction caller;
    (void)co_await gentest::async::when_all(skipping_child("skip reason from a joined child that is too long to store inline"),
                                            yielding_child());
    gentest::fail("a join returned after a skipped child");
}

gentest::awaitable<void> skip_in_foreign_task(LocalFx &) {
    co_await skipping_foreign_task("skip reason from a foreign coroutine that is too long to store inline");
    gentest::fail("a skipped foreign coroutine returned to its caller");
}

gentest::awaitable<void> skip_in_async_setup(SkipsInAsyncSetup &) {
    gentest::fail("a skipped async setUp entered the body");
    co_return;
}

gentest::awaitable<void> skip_in_setup(SkipsInSetup &) {
    gentest::fail("a skipped setUp entered the body");
    co_return;
}

gentest::awaitable<void> skip_with_mock_in_caller() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    co_await skipping_child("skip reason from a child of a coroutine that holds a mock");
}

gentest::awaitable<void> skip_with_mock_in_fixture(ExpectsCall &) {
    co_await gentest::async::yield();
    gentest::skip("skip reason from a body whose fixture holds a mock");
}

gentest::awaitable<void> escaping_std_exception(LocalFx &) {
    const auto message = std::make_unique<std::string>("exception from code built with exceptions");
    co_await gentest::async::yield();
    throw_runtime_error(*message);
}

gentest::awaitable<void> escaping_unknown_exception(LocalFx &) {
    co_await gentest::async::yield();
    throw_int(42);
}

gentest::awaitable<void> escaping_foreign_task(LocalFx &) {
    co_await throw_in_foreign_task("exception from a foreign coroutine built with exceptions");
}

void shared_skip_in_async_setup(SharedSkipsInAsyncSetup &) { gentest::fail("a skipped shared setUp entered the case"); }

gentest::awaitable<void> SharedSkipsWithMock::setUp() {
    gentest::mock<mocking::Calculator> calculator;
    gentest::expect(calculator, &mocking::Calculator::reset).times(1);
    co_await skipping_child("skip reason from a shared setUp that holds a mock");
}

void shared_skip_with_mock(SharedSkipsWithMock &) { gentest::fail("a skipped shared setUp entered the case"); }

} // namespace regressions::async_local_teardown_noexceptions
