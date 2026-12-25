#pragma once

#include "gentest/attributes.h"
#include "gentest/detail/runtime_context.h"
#include "gentest/runner.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <coroutine>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <future>
#include <memory>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <type_traits>
#include <utility>
#include <vector>

using namespace gentest::asserts;

namespace async {

inline gentest::async::manual_event server_ready;
inline gentest::async::manual_event client_done;
inline std::vector<std::string>     order;

inline gentest::async::manual_event concurrent_lvalue_value_child_started;
inline gentest::async::manual_event concurrent_lvalue_value_child_release;
inline gentest::async::manual_event concurrent_lvalue_void_child_started;
inline gentest::async::manual_event concurrent_lvalue_void_child_release;
inline gentest::async::manual_event concurrent_lvalue_first_waiter_done;
inline gentest::awaitable<int>      concurrent_lvalue_value_task;
inline gentest::awaitable<void>     concurrent_lvalue_void_task;

inline void reset_batch_if_previous_round_completed() {
    if (server_ready.is_set("batch server ready") && client_done.is_set("batch client done")) {
        server_ready.reset_all();
        client_done.reset_all();
        order.clear();
    }
}

inline gentest::async::manual_event live_demo_resume;
inline std::vector<std::string>     live_demo_order;

inline gentest::async::manual_event fail_fast_snapshot_release;
inline gentest::async::manual_event fail_fast_cancel_adopted_context_resume;
inline gentest::async::manual_event fail_fast_cancel_local_fixture_resume;
inline gentest::async::manual_event fail_fast_cancel_adopted_local_fixture_resume;
inline gentest::async::manual_event fail_fast_cancel_slow_adopted_resume;
inline gentest::async::manual_event fail_fast_cancel_adopted_skip_resume;
inline gentest::async::manual_event fail_fast_final_drain_fail_release;
inline gentest::async::manual_event fail_fast_final_drain_late_release;
inline gentest::async::manual_event local_unresumable_teardown_never;
inline std::atomic<int>             fail_fast_final_drain_waiters{0};
inline std::atomic<bool>            fail_fast_self_adopted_worker_started{false};
inline std::atomic<bool>            fail_fast_self_adopted_worker_done{true};
inline std::atomic<bool>            fail_fast_cancel_adopted_context_worker_started{false};
inline std::atomic<bool>            fail_fast_cancel_adopted_context_worker_done{true};
inline std::atomic<bool>            fail_fast_cancel_released_context_worker_started{false};
inline std::atomic<bool>            fail_fast_cancel_released_context_worker_done{true};
inline std::atomic<bool>            fail_fast_cancel_adopted_local_fixture_started{false};
inline std::atomic<bool>            fail_fast_cancel_adopted_local_fixture_worker_done{true};
inline std::atomic<bool>            fail_fast_cancel_adopted_local_fixture_torn_down{true};
inline std::atomic<bool>            fail_fast_cancel_adopted_local_fixture_frame_destroyed{true};
inline std::atomic<bool>            fail_fast_cancel_slow_adopted_worker_started{false};
inline std::atomic<bool>            fail_fast_cancel_slow_adopted_worker_done{true};
inline std::atomic<bool>            fail_fast_cancel_slow_adopted_frame_destroyed{true};
inline std::atomic<bool>            fail_fast_cancel_adopted_skip_worker_started{false};
inline std::atomic<bool>            fail_fast_cancel_adopted_skip_worker_done{true};
inline gentest::async::manual_event cancel_never;

inline gentest::async::manual_event live_direct_done;
inline gentest::async::future<int>  released_future;
inline gentest::async::manual_event released_event;
inline bool                         fail_fast_yield_poll_flag = false;
inline std::vector<std::string>     foreign_rethrow_events;

inline gentest::async::manual_event                          group_fence_release;
inline std::vector<std::string>                              group_fence_order;
inline gentest::async::manual_event                          timer_stress_start;
inline gentest::async::manual_event                          timer_stress_all_started;
inline gentest::async::manual_event                          timer_stress_all_done;
inline std::atomic<int>                                      timer_stress_started{0};
inline std::atomic<int>                                      timer_stress_completed{0};
inline std::atomic<std::chrono::steady_clock::duration::rep> timer_stress_deadline_ticks{0};
constexpr int                                                kTimerStressSleepers   = 4;
constexpr int                                                kTimerStressIterations = 32;

class JoiningThread {
  public:
    explicit JoiningThread(std::thread thread) : thread_(std::move(thread)) {}

    JoiningThread(const JoiningThread &)            = delete;
    JoiningThread &operator=(const JoiningThread &) = delete;

    JoiningThread(JoiningThread &&) noexcept            = delete;
    JoiningThread &operator=(JoiningThread &&) noexcept = delete;

    ~JoiningThread() {
        if (thread_.joinable()) {
            thread_.join();
        }
    }

  private:
    std::thread thread_;
};

inline gentest::async::manual_event suite_group_fence_release;
inline std::vector<std::string>     suite_group_fence_order;

inline gentest::async::manual_event process_exit_event;

struct ProcessExitSignal {
    ~ProcessExitSignal() { process_exit_event.set("exit"); }
};

inline ProcessExitSignal process_exit_signal;

struct FailFastSelfAdoptedExitWait {
    ~FailFastSelfAdoptedExitWait() {
        if (!fail_fast_self_adopted_worker_started.load(std::memory_order_acquire)) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!fail_fast_self_adopted_worker_done.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!fail_fast_self_adopted_worker_done.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast self-adopted worker did not finish\n", stderr);
            std::abort();
        }
    }
};

inline FailFastSelfAdoptedExitWait fail_fast_self_adopted_exit_wait;

struct FailFastCancelAdoptedContextExitWait {
    ~FailFastCancelAdoptedContextExitWait() {
        if (!fail_fast_cancel_adopted_context_worker_started.load(std::memory_order_acquire)) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!fail_fast_cancel_adopted_context_worker_done.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!fail_fast_cancel_adopted_context_worker_done.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast adopted context worker did not finish\n", stderr);
            std::abort();
        }
    }
};

inline FailFastCancelAdoptedContextExitWait fail_fast_cancel_adopted_context_exit_wait;

struct FailFastCancelReleasedContextExitWait {
    ~FailFastCancelReleasedContextExitWait() {
        if (!fail_fast_cancel_released_context_worker_started.load(std::memory_order_acquire)) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!fail_fast_cancel_released_context_worker_done.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!fail_fast_cancel_released_context_worker_done.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast released adopted context worker did not finish\n", stderr);
            std::abort();
        }
    }
};

inline FailFastCancelReleasedContextExitWait fail_fast_cancel_released_context_exit_wait;

struct FailFastCancelAdoptedLocalFixtureExitWait {
    ~FailFastCancelAdoptedLocalFixtureExitWait() {
        if (!fail_fast_cancel_adopted_local_fixture_started.load(std::memory_order_acquire)) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!fail_fast_cancel_adopted_local_fixture_worker_done.load(std::memory_order_acquire) &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!fail_fast_cancel_adopted_local_fixture_worker_done.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast adopted local fixture worker did not finish\n", stderr);
            std::abort();
        }
        if (!fail_fast_cancel_adopted_local_fixture_torn_down.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast canceled adopted async local fixture without teardown\n", stderr);
            std::abort();
        }
        if (!fail_fast_cancel_adopted_local_fixture_frame_destroyed.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast canceled adopted async frame was not destroyed after adopted release\n", stderr);
            std::abort();
        }
    }
};

inline FailFastCancelAdoptedLocalFixtureExitWait fail_fast_cancel_adopted_local_fixture_exit_wait;

struct FailFastCancelSlowAdoptedExitWait {
    ~FailFastCancelSlowAdoptedExitWait() {
        if (!fail_fast_cancel_slow_adopted_worker_started.load(std::memory_order_acquire)) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(3);
        while (!fail_fast_cancel_slow_adopted_worker_done.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!fail_fast_cancel_slow_adopted_worker_done.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast slow adopted worker did not finish\n", stderr);
            std::abort();
        }
        if (!fail_fast_cancel_slow_adopted_frame_destroyed.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast slow canceled adopted async frame was not destroyed after adopted release\n", stderr);
            std::abort();
        }
    }
};

inline FailFastCancelSlowAdoptedExitWait fail_fast_cancel_slow_adopted_exit_wait;

struct FailFastCancelAdoptedSkipExitWait {
    ~FailFastCancelAdoptedSkipExitWait() {
        if (!fail_fast_cancel_adopted_skip_worker_started.load(std::memory_order_acquire)) {
            return;
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(2);
        while (!fail_fast_cancel_adopted_skip_worker_done.load(std::memory_order_acquire) && std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        if (!fail_fast_cancel_adopted_skip_worker_done.load(std::memory_order_acquire)) {
            (void)std::fputs("fail-fast adopted skip worker did not finish\n", stderr);
            std::abort();
        }
    }
};

inline FailFastCancelAdoptedSkipExitWait fail_fast_cancel_adopted_skip_exit_wait;

inline gentest::async::manual_event                   adopted_resume_event;
inline std::shared_ptr<gentest::async::promise<void>> promise_order_source;
inline std::shared_ptr<gentest::async::promise<void>> explicit_blocked_source;
inline std::shared_ptr<gentest::async::promise<void>> empty_blocked_source;

constexpr int kLiveDemoRounds = 10;

struct LocalAsyncFixture : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    int value = 0;

    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        value = 42;
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        value = 0;
    }
};

struct LocalSyncFixture : gentest::FixtureSetup {
    int value = 0;

    void setUp() override { value = 7; }
};

struct LocalAsyncLifecycleFixture : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    int  value     = 0;
    bool setup     = false;
    bool torn_down = false;

    ~LocalAsyncLifecycleFixture() override {
        if (setup && !torn_down) {
            std::abort();
        }
    }

    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        setup = true;
        value = 123;
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        torn_down = true;
        value     = 0;
    }
};

struct FailFastCancelLocalFixture : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    bool setup     = false;
    bool torn_down = false;

    ~FailFastCancelLocalFixture() override {
        if (setup && !torn_down) {
            (void)std::fputs("fail-fast canceled async local fixture without teardown\n", stderr);
            (void)std::fflush(stderr);
            std::abort();
        }
    }

    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        setup = true;
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        torn_down = true;
    }
};

struct FailFastCancelAdoptedLocalFixture : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    bool setup     = false;
    bool torn_down = false;

    ~FailFastCancelAdoptedLocalFixture() override {
        if (setup && !torn_down) {
            (void)std::fputs("fail-fast canceled adopted async local fixture destroyed without teardown\n", stderr);
            (void)std::fflush(stderr);
            std::abort();
        }
    }

    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        fail_fast_cancel_adopted_local_fixture_torn_down.store(false, std::memory_order_release);
        setup = true;
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        torn_down = true;
        fail_fast_cancel_adopted_local_fixture_torn_down.store(true, std::memory_order_release);
    }
};

struct FailFastCancelAdoptedLocalFrameGuard {
    ~FailFastCancelAdoptedLocalFrameGuard() {
        fail_fast_cancel_adopted_local_fixture_frame_destroyed.store(true, std::memory_order_release);
    }
};

struct FailFastCancelSlowAdoptedFrameGuard {
    ~FailFastCancelSlowAdoptedFrameGuard() { fail_fast_cancel_slow_adopted_frame_destroyed.store(true, std::memory_order_release); }
};

struct UnsupportedSuspend {
    [[nodiscard]] constexpr bool await_ready() const noexcept { return false; }
    constexpr void               await_suspend(std::coroutine_handle<>) const noexcept {}
    constexpr void               await_resume() const noexcept {}
};

gentest::awaitable<void> wait_for_child_pass();

gentest::awaitable<int> wait_for_child_value();

gentest::awaitable<void> wait_for_child_throws();

gentest::awaitable<void> wait_for_child_never(gentest::async::manual_event &event);

gentest::awaitable<void> wait_for_nested_child_never(gentest::async::manual_event &event);

gentest::awaitable<int> concurrent_lvalue_value_child();

gentest::awaitable<void> concurrent_lvalue_void_child();

struct [[using gentest: fixture(suite)]] SharedSuiteAsyncFixture : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    static inline int                      setups    = 0;
    static inline SharedSuiteAsyncFixture *first     = nullptr;
    int                                    value     = 0;
    bool                                   saw_async = false;
    bool                                   saw_sync  = false;
    bool                                   saw_check = false;
    bool                                   torn_down = false;
    gentest::async::manual_event           release_async;
    std::vector<std::string>               events;

    ~SharedSuiteAsyncFixture() override {
        if ((saw_async || saw_sync || saw_check) && !torn_down) {
            std::abort();
        }
    }

    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        ++setups;
        first     = nullptr;
        value     = 10;
        saw_async = false;
        saw_sync  = false;
        saw_check = false;
        torn_down = false;
        release_async.reset_all();
        events.clear();
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        if (saw_async || saw_sync || saw_check) {
            EXPECT_TRUE(saw_async);
            EXPECT_TRUE(saw_sync);
            EXPECT_TRUE(saw_check);
            EXPECT_EQ(value, 20);
        }
        torn_down = true;
    }
};

struct [[using gentest: fixture(global)]] SharedGlobalAsyncFixture : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    static inline int                       setups    = 0;
    static inline SharedGlobalAsyncFixture *first     = nullptr;
    int                                     value     = 0;
    bool                                    saw_seed  = false;
    bool                                    saw_async = false;
    bool                                    saw_sync  = false;
    bool                                    saw_check = false;
    bool                                    torn_down = false;
    gentest::async::manual_event            release_async;
    std::vector<std::string>                events;

    ~SharedGlobalAsyncFixture() override {
        if ((saw_seed || saw_async || saw_sync || saw_check) && !torn_down) {
            std::abort();
        }
    }

    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        ++setups;
        first     = nullptr;
        value     = 100;
        saw_seed  = false;
        saw_async = false;
        saw_sync  = false;
        saw_check = false;
        torn_down = false;
        release_async.reset_all();
        events.clear();
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        if (saw_seed || saw_async || saw_sync || saw_check) {
            EXPECT_TRUE(saw_seed);
            EXPECT_TRUE(saw_async);
            EXPECT_TRUE(saw_sync);
            EXPECT_TRUE(saw_check);
            EXPECT_EQ(value, 200);
        }
        torn_down = true;
    }
};

struct [[using gentest: fixture(suite)]] BlockingSchedulerAdoptedFixture : gentest::AsyncFixtureSetup {
    bool setup = false;

    gentest::awaitable<void> setUp() override {
        gentest::async::manual_event release;
        auto                         context = gentest::get_current_context();
        auto                         started = std::make_shared<std::promise<void>>();
        auto                         ready   = started->get_future();
        std::promise<void>           resumed;
        auto                         resumed_ready = resumed.get_future();
        std::atomic<bool>            worker_saw_resume{false};

        {
            JoiningThread worker(std::thread([context = std::move(context), started = std::move(started), &release,
                                              resumed_ready = std::move(resumed_ready), &worker_saw_resume]() mutable {
                auto lease = gentest::set_current_context(context);
                started->set_value();
                release.set("adopted fixture setup released");
                worker_saw_resume.store(resumed_ready.wait_for(std::chrono::seconds(1)) == std::future_status::ready,
                                        std::memory_order_release);
            }));

            ready.wait();
            co_await release.wait("adopted fixture setup released");
            resumed.set_value();
        }
        EXPECT_TRUE(worker_saw_resume.load(std::memory_order_acquire));
        setup = true;
    }
};

// setUp joins an operation that throws with one that never finishes.
struct [[using gentest: fixture(suite)]] JoinedSetupFixture : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override;
};

// Each setUp records a failed check before it ends in another way.
struct [[using gentest: fixture(suite)]] CheckedThenAssertedSetupFixture : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override;
};

struct [[using gentest: fixture(suite)]] CheckedThenThrownSetupFixture : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override;
};

struct [[using gentest: fixture(suite)]] CheckedThenStuckSetupFixture : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override;
};

struct [[using gentest: fixture(suite)]] CheckedThenSkippedSetupFixture : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override;
};

// setUp can never resume, and the worker it joins asks for a guard only then.
struct [[using gentest: fixture(suite)]] LateWorkerSetupFixture : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override {
        const auto    context = gentest::get_current_context();
        JoiningThread worker(std::thread([context] {
            while (!context.stop_requested()) {
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            }
            auto lease = gentest::set_current_context(context);
            gentest::log("late worker logged after setUp could not resume");
        }));
        co_await cancel_never.wait("nothing sets this event");
    }
};

using SharedGlobalAsyncHandle   = std::shared_ptr<SharedGlobalAsyncFixture>;
using SharedGlobalAsyncRawAlias = SharedGlobalAsyncFixture *;

struct [[using gentest: fixture(suite)]] SharedSuiteUnresumableFixture : gentest::FixtureSetup, gentest::FixtureTearDown {
    int                          value     = 0;
    bool                         saw_async = false;
    bool                         saw_sync  = false;
    bool                         torn_down = false;
    gentest::async::manual_event never;

    ~SharedSuiteUnresumableFixture() override {
        if ((saw_async || saw_sync) && !torn_down) {
            std::abort();
        }
    }

    void setUp() override {
        value     = 300;
        saw_async = false;
        saw_sync  = false;
        torn_down = false;
        never.reset_all();
    }

    void tearDown() override {
        if (saw_async || saw_sync) {
            EXPECT_TRUE(saw_async);
            EXPECT_TRUE(saw_sync);
            EXPECT_EQ(value, 301);
        }
        torn_down = true;
    }
};

struct [[using gentest: fixture(global)]] SharedGlobalUnresumableFixture : gentest::FixtureSetup, gentest::FixtureTearDown {
    int                          value     = 0;
    bool                         saw_async = false;
    bool                         saw_sync  = false;
    bool                         torn_down = false;
    gentest::async::manual_event never;

    ~SharedGlobalUnresumableFixture() override {
        if ((saw_async || saw_sync) && !torn_down) {
            std::abort();
        }
    }

    void setUp() override {
        value     = 400;
        saw_async = false;
        saw_sync  = false;
        torn_down = false;
        never.reset_all();
    }

    void tearDown() override {
        if (saw_async || saw_sync) {
            EXPECT_TRUE(saw_async);
            EXPECT_TRUE(saw_sync);
            EXPECT_EQ(value, 401);
        }
        torn_down = true;
    }
};

struct [[using gentest: fixture(suite)]] GroupFenceSuiteFixture {};
struct [[using gentest: fixture(suite)]] GroupFenceFirstSuiteFixture {};
struct [[using gentest: fixture(suite)]] GroupFenceSecondSuiteFixture {};

struct LocalAsyncThrowingTeardownFixture : gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        throw std::runtime_error("async-teardown-secondary-marker");
    }
};

// Check lifetime without dereferencing a potentially expired reference.
template <int Id> struct ArgumentProbe {
    static inline int live = 0;
    int               value;

    explicit ArgumentProbe(int v) : value(v) { ++live; }
    ArgumentProbe(const ArgumentProbe &)            = delete;
    ArgumentProbe &operator=(const ArgumentProbe &) = delete;
    ~ArgumentProbe() { --live; }
};

using RowProbe     = ArgumentProbe<0>;
using DefaultProbe = ArgumentProbe<1>;

struct ArgumentCleanup : gentest::FixtureTearDown {
    void tearDown() override { EXPECT_EQ(RowProbe::live, 0); }
};

struct LocalAsyncFailingUnresumableTeardownFixture : gentest::AsyncFixtureTearDown {
    // Cancellation invokes tearDown before destroying the suspended frames.
    // The local fixture outlives those frames.
    ~LocalAsyncFailingUnresumableTeardownFixture() override {
        if (DefaultProbe::live == 0) {
            (void)std::fputs("async-default-argument-released\n", stderr);
        }
    }

    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        gentest::log("unresumable teardown log");
        EXPECT_TRUE(false, "async-local-unresumable-teardown-marker");
    }
};

struct CancelOrderFixture : gentest::FixtureTearDown {
    bool torn_down = false;

    void tearDown() override { torn_down = true; }
};

// A body local, such as a subscription, that still uses its fixture when destroyed.
struct UsesFixtureUntilDestroyed {
    CancelOrderFixture &fixture;

    ~UsesFixtureUntilDestroyed() {
        (void)std::fputs(fixture.torn_down ? "canceled body local outlived its fixture\n" : "canceled body local released first\n", stderr);
    }
};

// Its tearDown() is what stops a worker that the body joins.
struct StopsWorkerFixture : gentest::FixtureTearDown {
    std::atomic<bool> stopped{false};

    void tearDown() override { stopped.store(true, std::memory_order_release); }
};

struct ForeignRethrowFixture : gentest::FixtureTearDown {
    void tearDown() override { foreign_rethrow_events.emplace_back("fixture torn down"); }
};

[[using gentest: test("batch/server")]]
gentest::awaitable<void> server();

[[using gentest: test("batch/client")]]
gentest::awaitable<void> client();

[[using gentest: test("live_demo/00_suspended")]]
gentest::awaitable<void> live_demo_suspended();

[[using gentest: test("live_demo/01_driver")]]
gentest::awaitable<void> live_demo_driver();

[[using gentest: test("fail_fast/00_async_fail")]]
gentest::awaitable<void> fail_fast_async_fail();

[[using gentest: test("fail_fast/01_sync_should_not_run")]]
void fail_fast_sync_should_not_run();

[[using gentest: test("fail_fast_snapshot/00_async_fail_after_release")]]
gentest::awaitable<void> fail_fast_snapshot_async_fail_after_release();

[[using gentest: test("fail_fast_snapshot/01_async_should_not_run_after_failure")]]
gentest::awaitable<void> fail_fast_snapshot_async_should_not_run_after_failure();

[[using gentest: test("fail_fast_snapshot/02_release")]]
void fail_fast_snapshot_release_waiters();

[[using gentest: test("fail_fast_self_adopted/00_async_fails_with_adopted_worker")]]
gentest::awaitable<void> fail_fast_self_adopted_async_fails_with_adopted_worker();

[[using gentest: test("fail_fast_self_adopted/01_sync_should_not_run")]]
void fail_fast_self_adopted_sync_should_not_run();

[[using gentest: test("fail_fast_done_adopted_late/00_done_with_late_worker_log")]]
gentest::awaitable<void> fail_fast_done_adopted_late_done_with_late_worker_log();

[[using gentest: test("fail_fast_done_adopted_late/01_sync_failure")]]
void fail_fast_done_adopted_late_sync_failure();

[[using gentest: test("fail_fast_done_adopted_late/02_sync_should_not_run")]]
void fail_fast_done_adopted_late_sync_should_not_run();

[[using gentest: test("fail_fast_cancel_adopted_context/00_pending_worker_logs_after_cancel")]]
gentest::awaitable<void> fail_fast_cancel_adopted_context_pending_worker_logs_after_cancel();

[[using gentest: test("fail_fast_cancel_adopted_context/01_sync_failure")]]
void fail_fast_cancel_adopted_context_sync_failure();

[[using gentest: test("fail_fast_cancel_released_context/00_pending_worker_reuses_released_context"), death]]
gentest::awaitable<void> fail_fast_cancel_released_context_pending_worker_reuses_released_context();

[[using gentest: test("fail_fast_cancel_released_context/01_sync_failure")]]
void fail_fast_cancel_released_context_sync_failure();

[[using gentest: test("fail_fast_cancel_local_fixture/00_pending")]]
gentest::awaitable<void> fail_fast_cancel_local_fixture_pending(FailFastCancelLocalFixture &);

[[using gentest: test("fail_fast_cancel_local_fixture/01_sync_failure")]]
void fail_fast_cancel_local_fixture_sync_failure();

[[using gentest: test("fail_fast_cancel_adopted_local_fixture/00_pending")]]
gentest::awaitable<void> fail_fast_cancel_adopted_local_fixture_pending(FailFastCancelAdoptedLocalFixture &);

[[using gentest: test("fail_fast_cancel_adopted_local_fixture/01_sync_failure")]]
void fail_fast_cancel_adopted_local_fixture_sync_failure();

[[using gentest: test("fail_fast_cancel_order/00_pending")]]
gentest::awaitable<void> fail_fast_cancel_order_pending(CancelOrderFixture &fixture);

[[using gentest: test("fail_fast_cancel_order/01_sync_failure")]]
void fail_fast_cancel_order_sync_failure();

[[using gentest: test("fail_fast_cancel_late_worker/00_pending")]]
gentest::awaitable<void> fail_fast_cancel_late_worker_pending();

[[using gentest: test("fail_fast_cancel_late_worker/01_sync_failure")]]
void fail_fast_cancel_late_worker_sync_failure();

[[using gentest: test("fail_fast_cancel_unguarded_worker/00_pending")]]
gentest::awaitable<void> fail_fast_cancel_unguarded_worker_pending(StopsWorkerFixture &fixture);

[[using gentest: test("fail_fast_cancel_unguarded_worker/01_sync_failure")]]
void fail_fast_cancel_unguarded_worker_sync_failure();

[[using gentest: test("fail_fast_cancel_slow_adopted/00_pending_needs_resume")]]
gentest::awaitable<void> fail_fast_cancel_slow_adopted_pending_needs_resume();

[[using gentest: test("fail_fast_cancel_slow_adopted/01_sync_failure")]]
void fail_fast_cancel_slow_adopted_sync_failure();

[[using gentest: test("fail_fast_cancel_adopted_skip/00_pending_worker_logs_after_cancel")]]
gentest::awaitable<void> fail_fast_cancel_adopted_skip_pending_worker_logs_after_cancel();

[[using gentest: test("fail_fast_cancel_adopted_skip/01_sync_failure")]]
void fail_fast_cancel_adopted_skip_sync_failure();

[[using gentest: test("fail_fast_final_drain/00_async_fail_after_adopted_release")]]
gentest::awaitable<void> fail_fast_final_drain_async_fail_after_adopted_release();

[[using gentest: test("fail_fast_final_drain/01_async_should_not_run_after_failure")]]
gentest::awaitable<void> fail_fast_final_drain_async_should_not_run_after_failure();

// Regression for #263: a case that polls with yield() must not keep a
// fail-fast pump pass busy forever, or the later case that sets the flag never starts.
[[using gentest: test("fail_fast_yield_poll/00_async_polls_with_yield")]]
gentest::awaitable<void> fail_fast_yield_poll_async_polls_with_yield();

[[using gentest: test("fail_fast_yield_poll/01_sync_sets_flag")]]
void fail_fast_yield_poll_sync_sets_flag();

[[using gentest: test("timer/00_sleep_for_waits")]]
gentest::awaitable<void> timer_sleep_for_waits();

[[using gentest: test("timer/01_yield_resumes")]]
gentest::awaitable<void> timer_yield_resumes();

[[using gentest: test("timer/02_sleep_until_waits")]]
gentest::awaitable<void> timer_sleep_until_waits();

[[using gentest: test("timer/03_pending_sleep_allows_yielding_sibling")]]
gentest::awaitable<void> timer_pending_sleep_allows_yielding_sibling();

[[using gentest: test("timer_stress/00_ready_wins_expired_timeout")]]
gentest::awaitable<void> timer_stress_ready_wins_expired_timeout();

[[using gentest: test("timer_stress/01_timeout_cancels_late_event_waiter")]]
gentest::awaitable<void> timer_stress_timeout_cancels_late_event_waiter();

[[using gentest: test("timer_stress/02_timeout_cancels_inner_sleep_timer")]]
gentest::awaitable<void> timer_stress_timeout_cancels_inner_sleep_timer();

auto timer_stress_simultaneous_sleeper() -> gentest::awaitable<void>;

[[using gentest: test("timer_stress/03_simultaneous_driver")]]
gentest::awaitable<void> timer_stress_simultaneous_driver();

[[using gentest: test("timer_stress/04_simultaneous_sleeper_a")]]
gentest::awaitable<void> timer_stress_simultaneous_sleeper_a();

[[using gentest: test("timer_stress/05_simultaneous_sleeper_b")]]
gentest::awaitable<void> timer_stress_simultaneous_sleeper_b();

[[using gentest: test("timer_stress/06_simultaneous_sleeper_c")]]
gentest::awaitable<void> timer_stress_simultaneous_sleeper_c();

[[using gentest: test("timer_stress/07_simultaneous_sleeper_d")]]
gentest::awaitable<void> timer_stress_simultaneous_sleeper_d();

[[using gentest: test("wait_for/event_ready_before_timeout")]]
gentest::awaitable<void> wait_for_event_ready_before_timeout();

[[using gentest: test("wait_for/event_timeout_late_signal")]]
gentest::awaitable<void> wait_for_event_timeout_late_signal();

[[using gentest: test("wait_for/future_void_ready")]]
gentest::awaitable<void> wait_for_future_void_ready();

[[using gentest: test("wait_for/future_value_timeout")]]
gentest::awaitable<void> wait_for_future_value_timeout();

[[using gentest: test("wait_for/future_move_only_ready")]]
gentest::awaitable<void> wait_for_future_move_only_ready();

[[using gentest: test("wait_for/awaitable_pass")]]
gentest::awaitable<void> wait_for_awaitable_pass();

[[using gentest: test("wait_for/awaitable_value")]]
gentest::awaitable<void> wait_for_awaitable_value();

[[using gentest: test("wait_for/awaitable_exception")]]
gentest::awaitable<void> wait_for_awaitable_exception();

[[using gentest: test("wait_for/awaitable_timeout_cancels_stale_waiter")]]
gentest::awaitable<void> wait_for_awaitable_timeout_cancels_stale_waiter();

[[using gentest: test("wait_for/awaitable_timeout_cancels_nested_stale_waiter")]]
gentest::awaitable<void> wait_for_awaitable_timeout_cancels_nested_stale_waiter();

[[using gentest: test("lvalue_await/00_first_waiter")]]
gentest::awaitable<void> lvalue_await_first_waiter();

[[using gentest: test("lvalue_await/01_concurrent_waiter")]]
gentest::awaitable<void> lvalue_await_concurrent_waiter();

[[using gentest: test("lvalue_await/02_completed_reawait")]]
gentest::awaitable<void> lvalue_await_completed_awaitable();

[[using gentest: test("value/discard")]]
gentest::awaitable<int> value_discard();

[[using gentest: test("case_api/sync_fn_async_guard")]]
void case_api_sync_fn_async_guard();

[[using gentest: test("fixture/local_async")]]
gentest::awaitable<void> local_async_fixture(LocalAsyncFixture &fixture);

[[using gentest: test("fixture/mixed")]]
gentest::awaitable<void> mixed_fixtures(LocalSyncFixture &sync_fixture, LocalAsyncFixture &async_fixture);

[[using gentest: test("parameterized/temporary"),
  parameters(row, RowProbe{42})]] gentest::awaitable<int> parameterized_temporary(ArgumentCleanup &, const RowProbe &row);

[[using gentest: test("parameterized/value"), parameters(value, 1, 2, 3)]]
gentest::awaitable<void> parameterized_value(int value);

template <typename T>
[[using gentest: test("template/type"), template(T, int, long)]]
inline gentest::awaitable<void> template_type() {
    co_await gentest::async::yield();
    EXPECT_TRUE(std::is_integral_v<T>);
}

template <typename T>
[[using gentest: test("template/dependent_return"), template(T, int)]]
inline gentest::awaitable<T> dependent_return() {
    co_await gentest::async::yield();
    EXPECT_TRUE(false, "resumed typed coroutine");
    co_return T{};
}

[[using gentest: test("fixture/local_lifecycle/00_async_use")]]
gentest::awaitable<void> local_async_lifecycle_use(LocalAsyncLifecycleFixture &fixture);

[[using gentest: test("fixture/shared_async_adopted_setup")]]
void shared_async_adopted_setup(BlockingSchedulerAdoptedFixture &fixture);

[[using gentest: test("fixture/local_teardown_dual_failure")]]
gentest::awaitable<void> local_async_teardown_preserves_primary_failure(LocalAsyncThrowingTeardownFixture &);

[[using gentest: test("fixture/local_unresumable_teardown/00_async_never")]]
gentest::awaitable<void> local_async_unresumable_reports_teardown(LocalAsyncFailingUnresumableTeardownFixture &,
                                                                  const DefaultProbe &arg = DefaultProbe{17});

[[using gentest: test("fixture/joined_setup")]]
void joined_setup(JoinedSetupFixture &);

[[using gentest: test("fixture/checked_setup/00_asserted")]]
void checked_then_asserted_setup(CheckedThenAssertedSetupFixture &);

[[using gentest: test("fixture/checked_setup/01_thrown")]]
void checked_then_thrown_setup(CheckedThenThrownSetupFixture &);

[[using gentest: test("fixture/checked_setup/02_stuck")]]
void checked_then_stuck_setup(CheckedThenStuckSetupFixture &);

[[using gentest: test("fixture/checked_setup/03_skipped")]]
void checked_then_skipped_setup(CheckedThenSkippedSetupFixture &);

[[using gentest: test("fixture/late_worker_setup")]]
void late_worker_setup(LateWorkerSetupFixture &);

[[using gentest: test("fixture/unresumable_order/00_never")]]
gentest::awaitable<void> fixture_unresumable_order(CancelOrderFixture &fixture);

[[using gentest: test("fixture/unresumable_unguarded_worker")]]
gentest::awaitable<void> fixture_unresumable_unguarded_worker(StopsWorkerFixture &fixture);

[[using gentest: test("fixture/shared_suite/00_async_wait")]]
gentest::awaitable<void> shared_suite_async_wait(SharedSuiteAsyncFixture &fixture);

[[using gentest: test("fixture/shared_suite/01_sync_release")]]
void shared_suite_sync_release(SharedSuiteAsyncFixture &fixture);

[[using gentest: test("fixture/shared_suite/02_sync_check")]]
void shared_suite_sync_check(SharedSuiteAsyncFixture &fixture);

[[using gentest: test("fixture/shared_global/00_sync_seed")]]
void shared_global_sync_seed(SharedGlobalAsyncFixture &fixture);

[[using gentest: test("fixture/shared_global/01_async_wait")]]
gentest::awaitable<void> shared_global_async_wait(SharedGlobalAsyncHandle fixture);

[[using gentest: test("fixture/shared_global/02_sync_release")]]
void shared_global_sync_release(SharedGlobalAsyncRawAlias fixture);

[[using gentest: test("fixture/shared_global/03_sync_check")]]
void shared_global_sync_check(SharedGlobalAsyncFixture &fixture);

[[using gentest: test("fixture/shared_suite_unresumable/00_async_never")]]
gentest::awaitable<void> shared_suite_unresumable_never(SharedSuiteUnresumableFixture &fixture);

[[using gentest: test("fixture/shared_suite_unresumable/01_sync_after_never")]]
void shared_suite_unresumable_sync_after(SharedSuiteUnresumableFixture &fixture);

[[using gentest: test("fixture/shared_global_unresumable/00_async_never")]]
gentest::awaitable<void> shared_global_unresumable_never(SharedGlobalUnresumableFixture &fixture);

[[using gentest: test("fixture/shared_global_unresumable/01_sync_after_never")]]
void shared_global_unresumable_sync_after(SharedGlobalUnresumableFixture &fixture);

[[using gentest: test("fixture/group_fence/00_async_wait")]]
gentest::awaitable<void> fixture_group_fence_async_wait();

[[using gentest: test("fixture/group_fence/01_suite_release")]]
void fixture_group_fence_suite_release(LocalSyncFixture &local_fixture, GroupFenceSuiteFixture &);

[[using gentest: test("fixture/group_fence/02_suite_check")]]
void fixture_group_fence_suite_check(GroupFenceSuiteFixture &);

[[using gentest: test("fixture/group_fence_suite/00_async_wait")]]
gentest::awaitable<void> fixture_suite_group_fence_async_wait(GroupFenceFirstSuiteFixture &);

[[using gentest: test("fixture/group_fence_suite/01_second_release")]]
void fixture_suite_group_fence_second_release(GroupFenceSecondSuiteFixture &);

[[using gentest: test("fixture/group_fence_suite/02_second_check")]]
void fixture_suite_group_fence_second_check(GroupFenceSecondSuiteFixture &);

[[using gentest: test("adopted_resume/worker_releases")]]
gentest::awaitable<void> adopted_worker_releases();

[[using gentest: test("adopted_resume/worker_waits_for_resumed_ack")]]
gentest::awaitable<void> adopted_worker_waits_for_resumed_ack();

[[using gentest: test("promise/order/00_waiter")]]
gentest::awaitable<void> promise_first_terminal_waiter();

[[using gentest: test("promise/order/01_driver")]]
gentest::awaitable<void> promise_first_terminal_driver();

[[using gentest: test("promise/pre_blocked_before_wait")]]
gentest::awaitable<void> promise_pre_blocked_before_wait();

[[using gentest: test("blocked/explicit/00_waiter")]]
gentest::awaitable<void> explicit_blocked_waiter();

[[using gentest: test("blocked/explicit/01_driver")]]
gentest::awaitable<void> explicit_blocked_driver();

[[using gentest: test("blocked/after_failure")]]
gentest::awaitable<void> blocked_after_failure_reports_failure();

[[using gentest: test("blocked/empty_reason/00_waiter")]]
gentest::awaitable<void> empty_reason_blocked_waiter();

[[using gentest: test("blocked/empty_reason/01_driver")]]
gentest::awaitable<void> empty_reason_blocked_driver();

[[using gentest: test("outcome/xfail_expect_fail_after_suspend")]]
gentest::awaitable<void> outcome_xfail_expect_fail_after_suspend();

[[using gentest: test("outcome/xfail_throw_after_suspend")]]
gentest::awaitable<void> outcome_xfail_throw_after_suspend();

[[using gentest: test("outcome/xfail_xpass_after_suspend")]]
gentest::awaitable<void> outcome_xfail_xpass_after_suspend();

[[using gentest: test("outcome/skip_overrides_xfail_after_suspend")]]
gentest::awaitable<void> outcome_skip_overrides_xfail_after_suspend();

[[using gentest: test("outcome/runtime_skip_after_suspend")]]
gentest::awaitable<void> outcome_runtime_skip_after_suspend();

[[using gentest: test("outcome/skip_after_failure_is_fail_after_suspend")]]
gentest::awaitable<void> outcome_skip_after_failure_is_fail_after_suspend();

[[using gentest: test("waiter_lifetime/process_exit_unresumable")]]
gentest::awaitable<void> waiter_lifetime_process_exit_unresumable();

[[using gentest: test("foreign_coroutine/00_rethrows")]]
gentest::awaitable<void> foreign_coroutine_rethrows(ForeignRethrowFixture &);

[[using gentest: test("foreign_coroutine/01_locals_released_before_teardown")]]
void foreign_coroutine_locals_released_before_teardown();

[[using gentest: test("live_direct/00_async_waits")]]
gentest::awaitable<void> live_direct_async_waits();

[[using gentest: test("live_direct/01_sync_prints")]]
void live_direct_sync_prints();

[[using gentest: test("blocked/never_with_late_worker")]]
gentest::awaitable<void> blocked_never_with_late_worker();

[[using gentest: test("blocked/never_with_sequential_workers")]]
gentest::awaitable<void> blocked_never_with_sequential_workers();

[[using gentest: test("blocked/released_by_destruction/00_owner")]]
gentest::awaitable<void> blocked_owner_releases_others();

[[using gentest: test("blocked/released_by_destruction/01_promise_waiter")]]
gentest::awaitable<void> blocked_released_promise_waiter();

[[using gentest: test("blocked/released_by_destruction/02_event_waiter")]]
gentest::awaitable<void> blocked_released_event_waiter();

[[using gentest: test("blocked/released_by_destruction/03_never")]]
gentest::awaitable<void> blocked_after_released_cases();

[[using gentest: test("blocked/joined/00_when_all")]]
gentest::awaitable<void> blocked_when_all_after_exceptions();

[[using gentest: test("blocked/joined/01_when_any")]]
gentest::awaitable<void> blocked_when_any_after_failure();

[[using gentest: test("blocked/joined/02_already_caught")]]
gentest::awaitable<void> blocked_after_caught_join_exception();

[[using gentest: test("blocked/never")]]
gentest::awaitable<void> blocked_never();

[[using gentest: test("yield/unsupported_suspend_after_yield")]]
gentest::awaitable<void> unsupported_suspend_after_yield();

} // namespace async
