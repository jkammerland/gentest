#include "gentest/runner.h"

#include <coroutine>
#include <future>
#include <thread>
#include <utility>

namespace {

struct DetachedTask {
    struct promise_type {
        auto get_return_object() -> DetachedTask { return {}; }
        auto initial_suspend() noexcept -> std::suspend_never { return {}; }
        auto final_suspend() noexcept -> std::suspend_never { return {}; }
        void return_void() noexcept {}
        void unhandled_exception() noexcept {}
    };
};

void leased_function_thread_entry(gentest::CurrentContext context) {
    auto lease = gentest::set_current_context(std::move(context));
    gentest::log("leased function thread");
}

void leased_thread_context() {
    auto        context = gentest::current_context();
    std::thread worker([context] {
        auto lease = gentest::use_context(context);
        gentest::log("leased thread");
    });
    worker.join();
}

void leased_stored_lambda_thread_context() {
    auto context     = gentest::get_current_context();
    auto worker_body = [context] {
        auto lease = gentest::set_current_context(context);
        gentest::log("leased stored lambda");
    };
    std::thread worker(worker_body);
    worker.join();
}

void leased_function_thread_context() {
    auto        context = gentest::get_current_context();
    std::thread worker(leased_function_thread_entry, context);
    worker.join();
}

void leased_async_context() {
    auto context = gentest::get_current_context();
    auto worker  = std::async(std::launch::async, [context] {
        auto lease = gentest::set_current_context(context);
        gentest::log("leased async");
    });
    worker.wait();
}

void deferred_async_uses_waiting_thread_context() {
    auto worker = std::async(std::launch::deferred, [] {});
    worker.wait();
}

auto leased_coroutine_context(gentest::CurrentContext context) -> DetachedTask {
    co_await std::suspend_always{};
    auto lease = gentest::set_current_context(std::move(context));
    gentest::log("leased coroutine");
    co_return;
}

template <typename T> using TestTask = gentest::awaitable<T>;

template <typename T> auto managed_helper(T value) -> TestTask<T> {
    co_await gentest::async::yield();
    gentest::log("resumed helper");
    gentest::expect_true(true);
    co_return value;
}

auto owning_coroutine_context() -> gentest::awaitable<> {
    const int value = co_await managed_helper(42);
    gentest::expect_eq(value, 42);
    gentest::record_property("answer", value);
}

void directly_called_lambda() {
    auto check = [](int value) { gentest::expect_eq(value, 1); };
    check(1);
}

struct Increment {
    int operator()(int value) const { return value + 1; }
};

int checked(int value) {
    gentest::expect_eq(value, 1);
    return value;
}

void checked_operator_argument() { gentest::expect_eq(Increment{}(checked(1)), 2); }

// The worker holds a copy of the callable, but only the owning thread calls it.
void captured_lambda_outside_worker() {
    auto        check = [] { gentest::expect_true(true); };
    std::thread worker([check] { static_cast<void>(check); });
    worker.join();
    check();
}

} // namespace
