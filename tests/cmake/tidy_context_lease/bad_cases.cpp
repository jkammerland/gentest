#include "gentest/benchmark.h"
#include "gentest/diagnostics.h"
#include "gentest/runner.h"
#include "header_cases.hpp"

#include <chrono>
#include <coroutine>
#include <future>
#include <thread>
#include <vector>

using namespace gentest::asserts;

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

void function_thread_entry_without_context() { gentest::log("missing function thread lease"); }

void missing_thread_context() {
    header_tidy_context_lease::missing_header_thread_context();

    std::thread worker([] {
        gentest::log("missing thread lease");
        EXPECT_TRUE(true);
    });
    worker.join();
}

void discarded_guard() {
    std::thread worker([context = gentest::current_context()] {
        (void)gentest::use_context(context);
        gentest::log("discarded context guard");
    });
    worker.join();
}

void missing_async_context() {
    auto worker = std::async(std::launch::async, [] { gentest::expect(true); });
    worker.wait();
}

void leased_thread_outcome_context() {
    auto        context = gentest::current_context();
    std::thread worker([context] {
        auto lease = gentest::use_context(context);
        EXPECT_TRUE(true);
    });
    worker.join();
}

void stored_lambda_thread_context() {
    auto        worker_body = [] { gentest::expect(true); };
    std::thread worker(worker_body);
    worker.join();
}

void function_thread_context() {
    std::thread worker(function_thread_entry_without_context);
    worker.join();
}

void discarded_thread_context() {
    auto        context = gentest::get_current_context();
    std::thread worker([context] {
        static_cast<void>(gentest::set_current_context(context));
        gentest::log("discarded lease");
    });
    worker.join();
}

void expired_scope_thread_context() {
    auto        context = gentest::get_current_context();
    std::thread worker([context] {
        { auto lease = gentest::set_current_context(context); }
        gentest::expect(true);
    });
    worker.join();
}

void conditional_thread_context() {
    auto        context = gentest::get_current_context();
    std::thread worker([context] {
        if (context) {
            auto lease = gentest::set_current_context(context);
        }
        EXPECT_EQ(1, 1);
    });
    worker.join();
}

void control_init_scope_thread_context() {
    auto        context = gentest::get_current_context();
    std::thread worker([context] {
        if (auto lease = gentest::set_current_context(context); context) {
            (void)lease;
        }
        EXPECT_TRUE(true);
    });
    worker.join();
}

auto missing_coroutine_context() -> DetachedTask {
    co_await std::suspend_always{};
    gentest::require(true);
    co_return;
}

auto leased_coroutine_outcome_context(gentest::CurrentContext context) -> DetachedTask {
    co_await std::suspend_always{};
    auto lease = gentest::set_current_context(std::move(context));
    gentest::require(true);
    co_return;
}

auto worker_in_managed_coroutine() -> gentest::awaitable<> {
    co_await gentest::async::yield();
    std::thread worker([context = gentest::get_current_context()] {
        auto lease = gentest::set_current_context(context);
        gentest::record_property("worker", 1);
        gentest::record_data("bytes", {}, "application/octet-stream");
    });
    worker.join();
}

void matcher_assertions_in_threads() {
    using gentest::match::Eq;
    std::thread worker([] {
        gentest::expect_that(1, Eq(1));
        gentest::require_that(1, Eq(1));
        EXPECT_THAT(1, Eq(1));
        ASSERT_THAT(1, Eq(1));
    });
    worker.join();
}

void owner_calls_in_threads() {
    std::thread worker([] {
        auto note = gentest::diagnostic_context("worker");
        gentest::setBenchmarkDuration(std::chrono::seconds{1});
        gentest::recordTimingSamples("latency", std::vector{std::chrono::microseconds{1}});
    });
    worker.join();
}

} // namespace
