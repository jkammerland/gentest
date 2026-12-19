#include "../../src/async_scheduler_core.h"
#include "../../src/runner_async_executor.h"
#include "../../src/runner_async_scheduler.h"
#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/runtime_context.h"
#include "gentest/output_capture.h"
#include "gentest/runner.h"

#include <algorithm>
#include <atomic>
#include <barrier>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <future>
#include <latch>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace {

using namespace std::chrono_literals;
using namespace gentest::asserts;
using TimePoint = std::chrono::steady_clock::time_point;
using Token     = gentest::detail::AsyncScheduler::WaiterTokenPtr;

struct ManualClock {
    static inline std::atomic<std::int64_t> milliseconds{0};
    static auto now() noexcept -> TimePoint { return TimePoint{std::chrono::milliseconds{milliseconds.load()}}; }
};

class Scheduler final : public gentest::detail::AsyncScheduler {
  public:
    Scheduler() : core_({}, &ManualClock::now) {}
    ~Scheduler() override {
        deactivate();
        core_.cancel_all();
    }

    void post(std::coroutine_handle<> handle) override { core_.post(handle); }
    auto frame_for(std::coroutine_handle<> handle) const -> gentest::detail::AsyncFramePtr override { return core_.frame_for(handle); }
    void prepare_transfer(const gentest::detail::AsyncFramePtr &frame) override {
        core_.clear_suspend_state(frame);
        gentest::detail::AsyncScheduler::prepare_transfer(frame);
    }
    void begin_wait(std::coroutine_handle<> handle) noexcept override { core_.begin_wait(handle); }
    void post_frame(const gentest::detail::AsyncFramePtr &frame) override { core_.post(frame); }
    auto post_completion(gentest::detail::AsyncCompletion &&completion) -> bool override {
        if (before_admission) {
            before_admission();
        }
        return core_.post_completion(std::move(completion));
    }
    void block(std::coroutine_handle<> handle, std::string reason) override { core_.block(handle, std::move(reason)); }
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    void attach_child(std::coroutine_handle<> child, std::coroutine_handle<> parent) override { core_.attach_child(child, parent); }
    void attach_child_frame(const gentest::detail::AsyncFramePtr &child, std::coroutine_handle<> parent) override {
        core_.attach_child(child, parent);
    }
    auto make_waiter(std::coroutine_handle<> handle) -> Token override { return core_.make_waiter(handle, control()); }
    void schedule_timer(TimePoint deadline, const Token &token) override { timers_.emplace_back(deadline, token); }
    void cancel_waiters(std::coroutine_handle<> handle) noexcept override { core_.cancel_waiters(handle); }

    void start(gentest::detail::AsyncTask &task) {
        task.set_scheduler(this);
        core_.register_frame(0, task.frame());
        core_.post(task.frame());
    }
    auto pump() -> unsigned {
        gentest::detail::AsyncSchedulerScope scope(this);
        unsigned                             count = 0;
        while (auto ready = core_.pop_ready()) {
            count += ready.resume() ? 1U : 0U;
        }
        return count;
    }
    void fire_timers() {
        for (auto &[deadline, token] : timers_) {
            if (deadline <= ManualClock::now()) {
                token->post();
            }
        }
    }
    void advance_past_timers() {
        for (const auto &[deadline, token] : timers_) {
            (void)token;
            const auto next           = std::chrono::duration_cast<std::chrono::milliseconds>(deadline.time_since_epoch()).count() + 1;
            ManualClock::milliseconds = std::max(ManualClock::milliseconds.load(), next);
        }
        fire_timers();
    }
    void cancel_all() { core_.cancel_all(); }

    std::function<void()> before_admission;

  private:
    gentest::runner::AsyncSchedulerCore      core_;
    std::vector<std::pair<TimePoint, Token>> timers_;
};

enum class Reason { Received, Disconnected, Canceled };
struct Reply {
    Reason               reason;
    std::unique_ptr<int> value;
};
using Callback = std::function<bool(Reason, std::unique_ptr<int>)>;
static_assert(std::copy_constructible<gentest::async::continuation_handle>);

struct Source {
    Callback                            callback;
    Callback                            alternate;
    std::function<bool()>               cancellation_reply;
    std::function<void()>               withdraw_reply;
    gentest::async::continuation_handle next;
    std::stop_token                     stop;
    std::optional<Reply>                initial;
    std::function<void()>               on_publish;
    std::thread::id                     publisher;
    unsigned                            published           = 0;
    unsigned                            consumed            = 0;
    unsigned                            canceled            = 0;
    bool                                inline_completion   = false;
    bool                                registration_throws = false;
    std::promise<void>                 *registered          = nullptr;
};

struct Receive {
    Source                                                    &source;
    std::optional<Reply>                                       result;
    std::unique_ptr<std::stop_callback<std::function<void()>>> cancellation;

    auto await_ready() -> bool {
        if (!source.initial) {
            return false;
        }
        result = std::move(source.initial);
        return true;
    }
    template <typename Promise> void await_suspend(std::coroutine_handle<Promise> parent) {
        auto next = parent.promise().make_continuation();
        auto stop = next.stop_token();
        try {
            register_backend(next, stop);
            auto *scheduler       = gentest::detail::current_async_scheduler();
            source.withdraw_reply = [this, parent, scheduler] {
                source.next.cancel();
                scheduler->begin_wait(parent);
                auto acknowledgement      = gentest::detail::AsyncContinuationAccess::from_token(scheduler->make_waiter(parent));
                source.cancellation_reply = gentest::async::bind_continuation<>(
                    std::move(acknowledgement), [this]() noexcept { result.emplace(Reply{.reason = Reason::Canceled, .value = {}}); });
            };
            cancellation = std::make_unique<std::stop_callback<std::function<void()>>>(stop, [this] {
                ++source.canceled;
                if (source.cancellation_reply) {
                    (void)source.cancellation_reply();
                } else if (source.callback) {
                    (void)source.callback(Reason::Canceled, {});
                }
            });
        } catch (...) {
            next.cancel();
            throw;
        }
    }
    void register_backend(gentest::async::continuation_handle next, std::stop_token stop) {
        source.next   = next;
        source.stop   = std::move(stop);
        auto receiver = [this](Reason reason, std::unique_ptr<int> value) noexcept {
            result.emplace(Reply{.reason = reason, .value = std::move(value)});
            if (reason == Reason::Canceled) {
                return;
            }
            ++source.published;
            source.publisher = std::this_thread::get_id();
            if (source.on_publish) {
                source.on_publish();
            }
        };
        source.callback  = gentest::async::bind_continuation<Reason, std::unique_ptr<int>>(next, receiver);
        source.alternate = gentest::async::bind_continuation<Reason, std::unique_ptr<int>>(std::move(next), receiver);
        if (source.inline_completion) {
            source.callback(Reason::Received, std::make_unique<int>(31));
        }
        if (source.registration_throws) {
            source.next.cancel();
            throw std::runtime_error("registration failure");
        }
        if (source.registered) {
            source.registered->set_value();
        }
    }
    auto await_resume() -> Reply {
        ++source.consumed;
        if (result) {
            if (result->reason == Reason::Canceled) {
                throw gentest::async::operation_cancelled{};
            }
            return std::move(*result);
        }
        throw std::logic_error("resumed without a published reply");
    }
};

auto receive(Source &source, std::optional<Reply> &output) -> gentest::awaitable<void> {
    output = co_await Receive{.source = source, .result = {}};
}

auto timed_receive(Source &source, gentest::async::wait_status &status, std::optional<Reply> &output) -> gentest::awaitable<void> {
    auto result = co_await gentest::async::timeout_detail::timeout_awaitable<Receive, ManualClock>{
        Receive{.source = source, .result = {}}, TimePoint{100ms}, std::source_location::current()};
    status = result.status();
    if (result.ready()) {
        output.emplace(std::move(result).value());
    }
}

auto empty_and_void_callbacks() -> bool {
    gentest::async::continuation_handle empty;
    unsigned                            published = 0;
    if (empty || empty.try_invoke([&]() noexcept { ++published; })) {
        return false;
    }

    struct VoidWait {
        std::function<bool()> &callback;
        unsigned              &count;
        auto                   await_ready() const noexcept -> bool { return false; }
        void                   await_suspend(std::coroutine_handle<gentest::awaitable<void>::promise_type> parent) {
            callback = gentest::async::bind_continuation<>(parent.promise().make_continuation(), [this]() noexcept { ++count; });
        }
        void await_resume() const noexcept {}
    };
    std::function<bool()> callback;
    auto                  operation = [](auto &completion, unsigned &count) -> gentest::awaitable<void> {
        co_await VoidWait{.callback = completion, .count = count};
    };
    auto      task = operation(callback, published);
    Scheduler scheduler;
    scheduler.start(task);
    if (scheduler.pump() != 1) {
        return false;
    }
    callback();
    callback();
    if (published != 0) {
        return false;
    }
    return scheduler.pump() == 1 && task.handle().done() && !task.exception() && published == 1;
}

auto worker_competitors() -> bool {
    Source               source;
    std::optional<Reply> output;
    Scheduler            scheduler;
    auto                 task = receive(source, output);
    scheduler.start(task);
    if (scheduler.pump() != 1) {
        return false;
    }

    std::barrier start(3);
    std::thread  first([&] {
        start.arrive_and_wait();
        source.callback(Reason::Received, std::make_unique<int>(11));
    });
    std::thread  second([&] {
        start.arrive_and_wait();
        source.alternate(Reason::Disconnected, std::make_unique<int>(22));
    });
    start.arrive_and_wait();
    first.join();
    second.join();
    if (source.published != 0 || output || task.handle().done() || source.next.try_invoke()) {
        return false;
    }
    if (scheduler.pump() != 1 || task.exception() || !output || !output->value || source.published != 1 || source.consumed != 1 ||
        source.publisher != std::this_thread::get_id()) {
        return false;
    }
    return (output->reason == Reason::Received && *output->value == 11) || (output->reason == Reason::Disconnected && *output->value == 22);
}

auto inline_and_registration_failure() -> bool {
    for (bool throws : {false, true}) {
        Source source;
        source.inline_completion   = true;
        source.registration_throws = throws;
        std::optional<Reply> output;
        Scheduler            scheduler;
        auto                 task = receive(source, output);
        scheduler.start(task);
        const auto resumed = scheduler.pump();
        if (!task.handle().done() || resumed != (throws ? 1U : 2U)) {
            return false;
        }
        if (throws) {
            if (!task.exception() || output || source.published != 0) {
                return false;
            }
        } else if (task.exception() || !output || *output->value != 31 || source.published != 1) {
            return false;
        }
    }
    return true;
}

auto caught_registration_failure_can_await_again(bool timed) -> bool {
    Source source;
    source.inline_completion   = true;
    source.registration_throws = true;
    gentest::async::event<int> later;
    unsigned                   phase = 0;

    auto recover = [](Source &failed, gentest::async::event<int> &event, unsigned &step, bool use_timeout) -> gentest::awaitable<void> {
        try {
            if (use_timeout) {
                (void)co_await gentest::async::wait_for(Receive{.source = failed, .result = {}}, 1h);
            } else {
                (void)co_await Receive{.source = failed, .result = {}};
            }
        } catch (const std::runtime_error &) { step = 1; }

        // Neither the queued inline reply nor its admitted flag may leak into
        // a new yield or resume an event that has not received its own value.
        co_await gentest::async::yield();
        step            = 2;
        const int value = co_await event.wait("later");
        if (value == 17) {
            step = 3;
        }
    };
    Scheduler scheduler;
    auto      task = recover(source, later, phase, timed);
    scheduler.start(task);
    const auto resumed = scheduler.pump();
    if (resumed != (timed ? 5U : 2U) || task.handle().done() || phase != 2 || source.published != 0 || source.consumed != 0) {
        (void)std::fprintf(stderr, "registration recovery timed=%d resumes=%u done=%d phase=%u published=%u consumed=%u\n", timed, resumed,
                           task.handle().done(), phase, source.published, source.consumed);
        return false;
    }
    source.alternate(Reason::Received, std::make_unique<int>(99));
    if (scheduler.pump() != 0 || source.next) {
        return false;
    }

    later.set("later", 17);
    return scheduler.pump() == 1 && task.handle().done() && !task.exception() && phase == 3 && source.published == 0;
}

struct WorkerReleaseGate {
    using Wake = gentest::detail::TestContextInfo::AdoptedReleaseWake;

    std::shared_ptr<Wake>        released = std::make_shared<Wake>();
    std::shared_ptr<Wake>        gate     = std::make_shared<Wake>();
    std::latch                   started{1};
    std::jthread                 worker;
    std::unique_lock<std::mutex> gate_lock;

    void register_before_scheduler(const std::shared_ptr<gentest::detail::TestContextInfo> &ctx) const {
        gentest::detail::register_adopted_release_wake(ctx, released);
        gentest::detail::register_adopted_release_wake(ctx, gate);
    }

    void start() {
        worker = std::jthread([this, context = gentest::get_current_context()](const std::stop_token &stop) {
            auto               lease = gentest::set_current_context(context);
            std::latch         release(1);
            std::stop_callback callback(stop, [&] { release.count_down(); });
            started.count_down();
            release.wait();
        });
        started.wait();
    }

    void pause_notification() {
        // Listeners run in registration order. Pause between the last lease decrement
        // and the scheduler wake while the executor observes the zero count.
        gate_lock = std::unique_lock(gate->mtx);
        std::unique_lock lock(released->mtx);
        const auto       before = released->generation;
        worker.request_stop();
        released->cv.wait(lock, [&] { return released->generation != before; });
    }
};

// Keep the gate held until the runner returns. These factories are called through
// function pointers, so both cases share the probe for the duration of one batch.
std::unique_ptr<WorkerReleaseGate> batch_worker;

auto passing_owner() -> gentest::awaitable<void> {
    batch_worker->start();
    co_return;
}

auto passing_owner_task(void *) -> gentest::detail::AsyncTaskPtr {
    batch_worker->register_before_scheduler(gentest::detail::current_test());
    return gentest::detail::make_async_task(passing_owner());
}

struct ReleaseAtFrameDestruction {
    ~ReleaseAtFrameDestruction() { batch_worker->pause_notification(); }
};

auto failing_owner(std::unique_ptr<ReleaseAtFrameDestruction> delayed_release) -> gentest::awaitable<void> {
    if (!delayed_release) {
        batch_worker->pause_notification();
    }
    gentest::fail("stop the batch");
    co_return;
}

template <bool DuringCleanup> auto failing_owner_task(void *) -> gentest::detail::AsyncTaskPtr {
    return gentest::detail::make_async_task(failing_owner(DuringCleanup ? std::make_unique<ReleaseAtFrameDestruction>() : nullptr));
}

auto fail_fast_records_released_owner(bool during_cleanup) -> bool {
    using namespace gentest::runner;

    const gentest::Case cases[]{
        {.name = "released", .async_fn = &passing_owner_task, .is_async = true},
        {.name = "failure", .async_fn = during_cleanup ? &failing_owner_task<true> : &failing_owner_task<false>, .is_async = true},
    };
    const SuiteExecutionPlan plans[]{{.free_like = {0, 1}}};
    TestCounters             counters;
    RunAccumulator           acc;
    TestRunContext           state{.record_results = true, .output_mode = OutputMode::Compact, .acc = &acc};

    batch_worker       = std::make_unique<WorkerReleaseGate>();
    bool       stopped = false;
    const auto output  = gentest::capture_output([&] { stopped = run_tests_async_batch(state, cases, plans, true, counters); });
    batch_worker.reset();

    const auto       &items = acc.report_items;
    const std::size_t pass  = during_cleanup ? 1 : 0;
    const std::size_t fail  = during_cleanup ? 0 : 1;
    return stopped && counters.total == 2 && counters.passed == 1 && counters.failed == 1 && items.size() == 2 &&
           items[pass].name == "released" && items[pass].outcome == Outcome::Pass && items[fail].name == "failure" &&
           items[fail].outcome == Outcome::Fail && output.stdout_text == (during_cleanup ? "F." : ".F");
}

auto batch_only_revisits_changed_owners(bool close_before_notification) -> bool {
    constexpr std::size_t        last = 256;
    gentest::async::manual_event signal;
    WorkerReleaseGate            probe;
    std::size_t                  calls = 0;
    auto                         body  = [&](std::size_t owner) -> gentest::awaitable<void> {
        ++calls;
        if (owner == 0) {
            co_await signal.wait("last case");
        } else if (owner == 1) {
            probe.start();
        } else if (owner == last) {
            signal.set("last case");
        }
    };

    std::vector<gentest::runner::AsyncCaseRun> runs(last + 1);
    gentest::runner::BatchAsyncScheduler       scheduler(runs, nullptr);
    std::vector<std::size_t>                   completed;
    for (std::size_t owner = 0; owner <= last; ++owner) {
        auto &run   = runs[owner];
        run.ctxinfo = std::make_shared<gentest::detail::TestContextInfo>();
        gentest::detail::start_context(*run.ctxinfo);
        if (owner == 1 && close_before_notification) {
            probe.register_before_scheduler(run.ctxinfo);
        }
        run.task = gentest::detail::make_async_task(body(owner));
        scheduler.add_top_level(owner, *run.task);
        scheduler.run_ready();
        if (owner == last) {
            break;
        }

        // Neither the suspended head nor the completed owner awaiting a worker
        // should be visited for every unrelated completion.
        scheduler.take_completed(completed);
        if (owner == 0 ? !completed.empty() : completed != std::vector<std::size_t>{owner}) {
            return false;
        }
        run.finalized = owner > 1;
    }

    std::vector<std::size_t> expected{0, 1, last};
    if (close_before_notification) {
        probe.pause_notification();
        if (runs[1].ctxinfo->adopted_contexts.load() != 0) {
            return false;
        }
        runs[1].finalized = true;
        gentest::detail::close_context_to_late_operations(*runs[1].ctxinfo);
        expected = {0, last};
        probe.gate_lock.unlock();
    } else {
        probe.worker.request_stop();
    }

    // The last case completed first. A single pass must report the remaining owners in run order.
    probe.worker.join();
    scheduler.run_ready();
    scheduler.take_completed(completed);
    if (completed != expected || calls != runs.size()) {
        return false;
    }
    scheduler.take_completed(completed);

    // Empty drains have one end-of-queue callback. A stale active owner adds a visit.
    unsigned   progress = 0;
    const auto stopped  = scheduler.finish_unresumable({}, [&] {
        ++progress;
        return false;
    });
    return completed.empty() && !stopped && progress == 1;
}

auto admitted_completion_is_still_work() -> bool {
    Source                                     source;
    std::optional<Reply>                       output;
    std::vector<gentest::runner::AsyncCaseRun> runs(1);
    runs.front().ctxinfo = std::make_shared<gentest::detail::TestContextInfo>();
    gentest::detail::start_context(*runs.front().ctxinfo);
    runs.front().task = gentest::detail::make_async_task(receive(source, output));
    gentest::runner::BatchAsyncScheduler scheduler(runs, nullptr);
    scheduler.add_top_level(0, *runs.front().task);

    // The second progress callback runs after the ready queue was drained,
    // immediately before the scheduler decides whether any work remains.
    unsigned   progress    = 0;
    const bool interrupted = scheduler.finish_unresumable({}, [&] {
        if (++progress == 2) {
            std::thread worker([&] { source.callback(Reason::Received, std::make_unique<int>(83)); });
            worker.join();
        }
        return false;
    });
    return !interrupted && runs.front().task->handle().done() && runs.front().exception == gentest::runner::InvokeException::None &&
           output && *output->value == 83 && source.published == 1 && source.consumed == 1;
}

auto child_value() -> gentest::awaitable<int> {
    co_await gentest::async::yield();
    co_return 23;
}

auto child_void() -> gentest::awaitable<void> { co_await gentest::async::yield(); }

auto registration_failure_then_other_waits() -> bool {
    enum class Next { Event, Future, VoidFuture, Sleep, Child, VoidChild, Timed, Custom };
    struct State {
        Source                        failed;
        Source                        custom;
        gentest::async::event<int>    event;
        gentest::async::promise<int>  value;
        gentest::async::promise<void> signal;
        bool                          caught   = false;
        int                           received = 0;
    };
    auto recover = [](State &state, Next next) -> gentest::awaitable<void> {
        try {
            (void)co_await Receive{.source = state.failed, .result = {}};
        } catch (const std::runtime_error &) { state.caught = true; }

        switch (next) {
        case Next::Event: state.received = co_await state.event.wait("reply"); break;
        case Next::Future: state.received = co_await state.value.get_future(); break;
        case Next::VoidFuture:
            co_await state.signal.get_future();
            state.received = 23;
            break;
        case Next::Sleep:
            co_await gentest::async::sleep_for(1h);
            state.received = 23;
            break;
        case Next::Child: state.received = co_await child_value(); break;
        case Next::VoidChild:
            co_await child_void();
            state.received = 23;
            break;
        case Next::Timed: {
            auto result = co_await gentest::async::wait_for(state.event.wait("reply"), 1h);
            if (result.ready()) {
                state.received = result.value();
            }
            break;
        }
        case Next::Custom: {
            auto result    = co_await Receive{.source = state.custom, .result = {}};
            state.received = *result.value;
            break;
        }
        }
    };

    for (const auto next :
         {Next::Event, Next::Future, Next::VoidFuture, Next::Sleep, Next::Child, Next::VoidChild, Next::Timed, Next::Custom}) {
        ManualClock::milliseconds = 0;
        State state;
        state.failed.inline_completion   = true;
        state.failed.registration_throws = true;
        auto      task                   = recover(state, next);
        Scheduler scheduler;
        scheduler.start(task);
        (void)scheduler.pump();

        if (!state.caught || state.failed.published != 0) {
            return false;
        }
        switch (next) {
        case Next::Event:
        case Next::Timed: state.event.set("reply", 23); break;
        case Next::Future: state.value.set_value(23); break;
        case Next::VoidFuture: state.signal.set_value(); break;
        case Next::Sleep: scheduler.advance_past_timers(); break;
        case Next::Custom: state.custom.callback(Reason::Received, std::make_unique<int>(23)); break;
        case Next::Child:
        case Next::VoidChild: break;
        }
        (void)scheduler.pump();
        if (!task.handle().done() || task.exception() || state.received != 23 || state.failed.published != 0) {
            (void)std::fprintf(stderr, "failed registration recovery: next=%d, received=%d, published=%u\n", static_cast<int>(next),
                               state.received, state.failed.published);
            return false;
        }
    }
    return true;
}

struct ImmovableReady {
    ImmovableReady()                       = default;
    ImmovableReady(const ImmovableReady &) = delete;
    ImmovableReady(ImmovableReady &&)      = delete;

    auto await_ready() const noexcept -> bool { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    auto await_resume() const noexcept -> int { return 3; }
};

struct FreeAwaitable {
    FreeAwaitable()                      = default;
    FreeAwaitable(const FreeAwaitable &) = delete;
    FreeAwaitable(FreeAwaitable &&)      = delete;
};
auto operator co_await(FreeAwaitable) noexcept -> ImmovableReady { return {}; }

struct MemberAwaitable {
    auto operator co_await() && noexcept -> ImmovableReady { return {}; }
};

struct FalseWait {
    unsigned &published;

    auto                             await_ready() const noexcept -> bool { return false; }
    template <typename Promise> auto await_suspend(std::coroutine_handle<Promise> parent) const -> bool {
        auto next = parent.promise().make_continuation();
        (void)next.try_invoke([&count = published]() noexcept { ++count; });
        // Returning false ends this await immediately; no callback may retain
        // permission to resume it after the awaiter has been destroyed.
        next.cancel();
        return false;
    }
    auto await_resume() const noexcept -> int { return 5; }
};

struct HandleWait {
    auto                             await_ready() const noexcept -> bool { return false; }
    template <typename Promise> auto await_suspend(std::coroutine_handle<Promise> parent) const -> std::coroutine_handle<> {
        (void)parent.promise().make_continuation().try_invoke();
        return std::noop_coroutine();
    }
    void await_resume() const noexcept {}
};

auto standard_awaiter_forms() -> bool {
    auto operation = [](unsigned &published) -> gentest::awaitable<int> {
        ImmovableReady local;
        int            value = co_await local;
        value += co_await ImmovableReady{};
        value += co_await FreeAwaitable{};
        value += co_await MemberAwaitable{};
        value += co_await FalseWait{published};
        co_await HandleWait{};
        co_return value;
    };

    unsigned  published = 0;
    auto      task      = operation(published);
    Scheduler scheduler;
    scheduler.start(task);
    if (scheduler.pump() != 2 || !task.handle().done() || task.exception() || task.await_resume() != 17 || published != 0) {
        return false;
    }

    auto void_operation = []() -> gentest::awaitable<void> {
        if (co_await FreeAwaitable{} != 3) {
            throw std::logic_error("immovable awaitable operand lost its value");
        }
    };
    auto void_task = void_operation();
    scheduler.start(void_task);
    return scheduler.pump() == 1 && void_task.handle().done() && !void_task.exception();
}

auto registration_cleanup_before_ordinary_await() -> bool {
    struct Progress {
        unsigned published = 0;
        unsigned phase     = 0;
    };

    for (const bool throws : {false, true}) {
        Source source;
        source.inline_completion   = true;
        source.registration_throws = true;
        Progress progress;
        auto     operation = [](Source &failed, Progress &state, bool registration_throws) -> gentest::awaitable<void> {
            if (registration_throws) {
                try {
                    (void)co_await Receive{.source = failed, .result = {}};
                } catch (const std::runtime_error &) { state.phase = 1; }
            } else {
                (void)co_await FalseWait{state.published};
                state.phase = 1;
            }

            // No framework registration occurs here to retire a generation.
            // Awaiter-owned cancellation must already suppress the old callback.
            co_await std::suspend_always{};
            state.phase = 2;
        };
        auto      task = operation(source, progress, throws);
        Scheduler scheduler;
        scheduler.start(task);
        if (scheduler.pump() != 1 || task.handle().done() || progress.phase != 1 || progress.published != 0 || source.published != 0) {
            return false;
        }
        if (throws) {
            source.alternate(Reason::Received, std::make_unique<int>(99));
        }
        if (scheduler.pump() != 0 || progress.phase != 1 || source.published != 0) {
            return false;
        }
    }
    return true;
}

auto named_timeout_registration_failure() -> bool {
    for (const bool inline_completion : {false, true}) {
        Source source;
        source.inline_completion   = inline_completion;
        source.registration_throws = true;
        unsigned phase             = 0;
        auto     operation         = [](Source &failed, unsigned &step) -> gentest::awaitable<void> {
            auto wait = gentest::async::wait_for(Receive{.source = failed, .result = {}}, 1h);
            try {
                (void)co_await wait;
            } catch (const std::runtime_error &) { step = 1; }
            // The named wrapper remains alive through this unrelated suspension.
            co_await std::suspend_always{};
            step = 2;
        };
        auto      task = operation(source, phase);
        Scheduler scheduler;
        scheduler.start(task);
        if (scheduler.pump() != 4 || phase != 1 || task.handle().done()) {
            return false;
        }
        scheduler.advance_past_timers();
        if (scheduler.pump() != 0 || phase != 1 || task.handle().done() || source.published != 0 || source.next ||
            source.alternate(Reason::Received, std::make_unique<int>(99))) {
            return false;
        }
    }
    return true;
}

auto factory_issues_fresh_generation() -> bool {
    struct Wait {
        gentest::async::continuation_handle &first;
        gentest::async::continuation_handle &second;
        auto                                 await_ready() const noexcept -> bool { return false; }
        void                                 await_suspend(std::coroutine_handle<gentest::awaitable<void>::promise_type> parent) const {
            first = parent.promise().make_continuation();
            (void)first.try_invoke();
            second = parent.promise().make_continuation();
        }
        void await_resume() const noexcept {}
    };
    auto operation = [](auto &first, auto &second) -> gentest::awaitable<void> { co_await Wait{first, second}; };
    gentest::async::continuation_handle first, second;
    auto                                task = operation(first, second);
    Scheduler                           scheduler;
    scheduler.start(task);
    if (scheduler.pump() != 1 || task.handle().done() || first || !second) {
        return false;
    }

    auto competitor = second;
    if (first.try_invoke() || !competitor.try_invoke() || second.try_invoke()) {
        return false;
    }
    return scheduler.pump() == 1 && task.handle().done() && !task.exception();
}

auto stale_and_canceled() -> bool {
    Source   first, second;
    unsigned phase = 0;
    // Both sources intentionally exercise successive registrations of the same awaitable type.
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    auto sequence = [](Source &a, Source &b, unsigned &step) -> gentest::awaitable<void> {
        (void)co_await Receive{.source = a, .result = {}};
        step = 1;
        (void)co_await Receive{.source = b, .result = {}};
        step = 2;
    };
    Scheduler scheduler;
    auto      task = sequence(first, second, phase);
    scheduler.start(task);
    if (scheduler.pump() != 1) {
        return false;
    }
    first.callback(Reason::Received, std::make_unique<int>(1));
    if (scheduler.pump() != 1 || phase != 1) {
        return false;
    }
    first.alternate(Reason::Disconnected, std::make_unique<int>(99));
    if (scheduler.pump() != 0 || first.published != 1 || second.published != 0 || phase != 1) {
        return false;
    }

    second.callback(Reason::Received, std::make_unique<int>(2));
    scheduler.cancel_all();
    task = {};
    second.alternate(Reason::Received, std::make_unique<int>(3));
    return scheduler.pump() == 0 && phase == 1 && second.published == 0 && second.stop.stop_requested();
}

auto publication_can_release_owner() -> bool {
    Source               source;
    std::optional<Reply> output;
    Scheduler            scheduler;
    auto                 task = receive(source, output);
    scheduler.start(task);
    if (scheduler.pump() != 1) {
        return false;
    }
    auto frame        = std::weak_ptr(task.frame());
    bool retained     = false;
    source.on_publish = [&] {
        task = {};
        scheduler.cancel_all();
        source.callback  = {};
        source.alternate = {};
        retained         = !frame.expired();
    };
    source.callback(Reason::Received, std::make_unique<int>(7));
    return scheduler.pump() == 0 && retained && frame.expired() && source.published == 1 && !output;
}

auto stop_callback_can_reset_owner() -> bool {
    Source               source;
    std::optional<Reply> output;
    Scheduler            scheduler;
    auto                 task = receive(source, output);
    scheduler.start(task);
    if (scheduler.pump() != 1) {
        return false;
    }
    auto               frame    = std::weak_ptr(task.frame());
    auto               late     = std::move(source.callback);
    bool               retained = false;
    std::stop_callback stop(source.stop, [&] {
        retained = !frame.expired();
        task     = {};
        scheduler.cancel_all();
        source.alternate = {};
    });
    task = {};
    late(Reason::Received, std::make_unique<int>(5));
    return retained && frame.expired() && !output && source.published == 0 && scheduler.pump() == 0;
}

auto native_parent_resume_can_release_owner() -> bool {
    struct State {
        bool destroyed           = false;
        bool retained_in_release = false;
        bool release_called      = false;
        bool after_child         = false;
    } state;
    struct Scope {
        State &state;
        ~Scope() { state.destroyed = true; }
    };

    Source                                     source;
    std::optional<Reply>                       output;
    Scheduler                                  scheduler;
    gentest::awaitable<>                       parent;
    std::weak_ptr<gentest::detail::AsyncFrame> frame;
    std::function<void()>                      release = [&] {
        state.release_called = true;
        parent               = {};
        scheduler.cancel_all();
        state.retained_in_release = !frame.expired() && !state.destroyed;
    };

    // The queued completion retains the child. Its native transfer must also
    // retain the parent when resumed application code releases every other owner.
    auto operation = [](Source &input, std::optional<Reply> &result, State &progress,
                        std::function<void()> &on_resume) -> gentest::awaitable<> {
        Scope lifetime{progress};
        co_await receive(input, result);
        on_resume();
        progress.after_child = true;
    };
    parent = operation(source, output, state, release);
    frame  = parent.frame();
    scheduler.start(parent);
    if (scheduler.pump() != 1 || parent.handle().done()) {
        return false;
    }
    source.callback(Reason::Received, std::make_unique<int>(71));
    (void)scheduler.pump();
    return state.release_called && state.retained_in_release && state.after_child && state.destroyed && frame.expired() && output &&
           *output->value == 71;
}

auto rejected_payload_can_reenter_scheduler() -> bool {
    Source               first, second;
    std::optional<Reply> first_output, second_output;
    Scheduler            scheduler;
    auto                 first_task  = receive(first, first_output);
    auto                 second_task = receive(second, second_output);
    scheduler.start(first_task);
    scheduler.start(second_task);
    if (scheduler.pump() != 2) {
        return false;
    }

    // Cancel after the producer enters the control gate, before inbox admission.
    std::latch       entered(1), canceled(1);
    std::atomic_bool first_submission{true};
    scheduler.before_admission = [&] {
        if (first_submission.exchange(false)) {
            entered.count_down();
            canceled.wait();
        }
    };
    bool        accepted = true;
    std::thread worker([&] {
        // Rejected payload destruction submits another live operation.
        std::shared_ptr<void> release(nullptr, [&](void *) noexcept { second.callback(Reason::Received, std::make_unique<int>(81)); });
        accepted = first.next.try_invoke([release = std::move(release)]() noexcept { (void)release; });
    });
    entered.wait();
    first_task = {};
    canceled.count_down();
    worker.join();

    return !accepted && !first_output && second.published == 0 && scheduler.pump() == 1 && !second_task.exception() && second_output &&
           *second_output->value == 81;
}

auto shutdown_and_late_callbacks() -> bool {
    Source               source;
    std::optional<Reply> output;
    auto                 task  = receive(source, output);
    auto                 frame = std::weak_ptr(task.frame());
    {
        Scheduler scheduler;
        scheduler.start(task);
        if (scheduler.pump() != 1) {
            return false;
        }
        source.callback(Reason::Received, std::make_unique<int>(1));
    }
    task = {};
    std::thread worker([&] { source.alternate(Reason::Disconnected, std::make_unique<int>(2)); });
    worker.join();
    return frame.expired() && source.published == 0 && !output && source.stop.stop_requested();
}

auto deadline_arbitration(int admitted_ms, bool timer_first = false, bool already_ready = false) -> bool {
    ManualClock::milliseconds = already_ready ? 200 : 0;
    Source source;
    if (already_ready) {
        source.initial.emplace(Reply{.reason = Reason::Received, .value = std::make_unique<int>(42)});
    }
    std::optional<Reply> output;
    auto                 status = gentest::async::wait_status::ready;
    Scheduler            scheduler;
    auto                 task = timed_receive(source, status, output);
    scheduler.start(task);
    const auto started = scheduler.pump();
    if (started != (already_ready ? 1U : 2U)) {
        (void)std::fprintf(stderr, "deadline start admitted=%d ready=%d resumes=%u\n", admitted_ms, already_ready, started);
        return false;
    }
    if (!already_ready) {
        ManualClock::milliseconds = admitted_ms;
        if (timer_first) {
            scheduler.fire_timers();
        }
        std::thread worker([&] { source.callback(Reason::Disconnected, std::make_unique<int>(42)); });
        worker.join();
        if (source.published != 0 || task.handle().done()) {
            return false;
        }
        ManualClock::milliseconds = 300;
        scheduler.fire_timers();
        const auto delivered = scheduler.pump();
        if (delivered != 3) {
            (void)std::fprintf(stderr, "deadline delivery admitted=%d resumes=%u done=%d published=%u consumed=%u canceled=%u stop=%d\n",
                               admitted_ms, delivered, task.handle().done(), source.published, source.consumed, source.canceled,
                               source.stop.stop_requested());
            return false;
        }
    }
    if (!task.handle().done() || task.exception()) {
        return false;
    }
    const bool expected_ready = already_ready || (!timer_first && admitted_ms < 100);
    if (expected_ready) {
        return status == gentest::async::wait_status::ready && output && *output->value == 42 && source.consumed == 1 &&
               !source.stop.stop_requested();
    }
    return status == gentest::async::wait_status::timeout && !output && source.published == 1 && source.consumed == 1 &&
           source.canceled == 1 && source.stop.stop_requested();
}

auto cancel_admitted_callback_preserves_timeout(bool timer_due_before_cancel) -> bool {
    ManualClock::milliseconds = 0;
    Source               source;
    std::optional<Reply> output;
    auto                 status = gentest::async::wait_status::ready;
    auto                 task   = timed_receive(source, status, output);
    Scheduler            scheduler;
    scheduler.start(task);
    if (scheduler.pump() != 2) {
        return false;
    }

    ManualClock::milliseconds = 90;
    source.callback(Reason::Received, std::make_unique<int>(42));
    if (timer_due_before_cancel) {
        ManualClock::milliseconds = 100;
        scheduler.fire_timers();
    }
    // The backend withdraws its value but still promises a terminal cancellation reply.
    source.withdraw_reply();
    if (source.callback(Reason::Received, std::make_unique<int>(99)) || source.alternate(Reason::Received, std::make_unique<int>(101))) {
        return false;
    }

    // Withdrawing the queued value must not withdraw the deadline competitor.
    // Exercise both an already-due timer and a timer that expires afterward.
    ManualClock::milliseconds = 100;
    scheduler.fire_timers();
    return scheduler.pump() == 3 && task.handle().done() && !task.exception() && status == gentest::async::wait_status::timeout &&
           !output && source.published == 0 && source.consumed == 1 && source.canceled == 1 && source.stop.stop_requested();
}

auto reference_arguments_are_owned() -> bool {
    struct TextWait {
        std::function<bool(const std::string &)> &callback;
        std::string                               value;
        auto                                      await_ready() const noexcept -> bool { return false; }
        void await_suspend(std::coroutine_handle<gentest::awaitable<std::string>::promise_type> parent) {
            callback = gentest::async::bind_continuation<const std::string &>(
                parent.promise().make_continuation(), [this, owned = std::make_unique<int>(1)](std::string text) noexcept {
                    value = std::move(text);
                    (void)owned;
                });
        }
        auto await_resume() -> std::string { return std::move(value); }
    };
    std::function<bool(const std::string &)> callback;
    auto                                     text_task = [](auto &completion) -> gentest::awaitable<std::string> {
        co_return co_await TextWait{.callback = completion, .value = {}};
    };
    auto      task = text_task(callback);
    Scheduler scheduler;
    scheduler.start(task);
    if (scheduler.pump() != 1) {
        return false;
    }
    std::string original = "provider stack value";
    callback(original);
    original = "changed before runner delivery";
    return scheduler.pump() == 1 && !task.exception() && task.await_resume() == "provider stack value";
}

auto blocking_external_completion(int cancellation) -> bool {
    Source             source;
    std::promise<void> registered;
    source.registered          = &registered;
    auto                 ready = registered.get_future();
    std::optional<Reply> output;
    std::string          error;
    bool                 completed = false;
    std::thread::id      runner_thread;
    std::thread          runner([&] {
        runner_thread = std::this_thread::get_id();
        completed     = gentest::detail::run_async_task_blocking(receive(source, output), "external completion", error);
    });
    ready.get();
    bool               stop_on_owner = false;
    std::stop_callback stopped(source.stop, [&] {
        auto context  = gentest::detail::current_test();
        stop_on_owner = std::this_thread::get_id() == runner_thread && context && context->display_name == "external completion";
    });
    if (cancellation == 1) {
        source.next.cancel();
    } else if (cancellation == 2) {
        source.callback  = {};
        source.alternate = {};
        source.next      = {};
    } else {
        source.callback(Reason::Received, std::make_unique<int>(64));
    }
    runner.join();
    if (cancellation != 0) {
        return !completed && !error.empty() && !output && source.published == 0 && stop_on_owner;
    }
    return completed && error.empty() && output && *output->value == 64 && source.publisher == runner_thread;
}

Source                       runner_source;
gentest::async::manual_event runner_finished;
bool                         runner_received          = false;
bool                         receiver_context_matches = false;

auto runner_receive() -> gentest::awaitable<void> {
    auto      *context       = gentest::detail::current_test().get();
    const auto thread        = std::this_thread::get_id();
    runner_source.on_publish = [context] { receiver_context_matches = gentest::detail::current_test().get() == context; };
    auto result              = co_await gentest::async::wait_for(Receive{.source = runner_source, .result = {}}, 1h);
    ASSERT_TRUE(result.ready());
    auto reply = std::move(result).value();
    EXPECT_EQ(*reply.value, 73);
    EXPECT_TRUE(receiver_context_matches);
    EXPECT_EQ(runner_source.publisher, thread);
    runner_received = true;
    runner_finished.set("receiver completed");
}

auto runner_produce() -> gentest::awaitable<void> {
    ASSERT_TRUE(static_cast<bool>(runner_source.callback));
    std::thread worker([] { runner_source.callback(Reason::Received, std::make_unique<int>(73)); });
    worker.join();
    EXPECT_EQ(runner_source.published, 0U);
    EXPECT_FALSE(runner_received);
    co_await gentest::async::yield();
    co_await runner_finished.wait("receiver completed");
    EXPECT_TRUE(runner_received);
}

void unused_sync(void *) {}
auto runner_receive_fn(void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(runner_receive()); }
auto runner_produce_fn(void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(runner_produce()); }

const gentest::Case kCases[] = {
    {.name     = "async/completion/00_receive",
     .fn       = &unused_sync,
     .file     = __FILE__,
     .line     = __LINE__,
     .suite    = "async/completion",
     .async_fn = &runner_receive_fn,
     .is_async = true},
    {.name     = "async/completion/01_produce",
     .fn       = &unused_sync,
     .file     = __FILE__,
     .line     = __LINE__,
     .suite    = "async/completion",
     .async_fn = &runner_produce_fn,
     .is_async = true},
};

auto check(bool result, const char *name) -> bool {
    if (!result) {
        (void)std::fprintf(stderr, "%s failed\n", name);
    }
    return result;
}

} // namespace

int main(int argc, char **argv) try {
    const bool admitted_work     = check(admitted_completion_is_still_work(), "completion admitted after drain is still work");
    const bool recovered_untimed = check(caught_registration_failure_can_await_again(false), "caught untimed registration failure");
    const bool recovered_timed   = check(caught_registration_failure_can_await_again(true), "caught timed registration failure");
    if (!admitted_work || !recovered_untimed || !recovered_timed) {
        return 1;
    }

    if (!check(fail_fast_records_released_owner(false), "fail-fast must record the released owner before the failing case") ||
        !check(fail_fast_records_released_owner(true), "fail-fast must retain a result released during frame cleanup") ||
        !check(batch_only_revisits_changed_owners(false), "batch completions must track only changed owners in run order") ||
        !check(batch_only_revisits_changed_owners(true), "late release notifications must retire closed batch owners") ||
        !check(empty_and_void_callbacks(), "empty and void callbacks") ||
        !check(standard_awaiter_forms(), "standard awaiter lookup, lifetimes, and suspension return forms") ||
        !check(registration_cleanup_before_ordinary_await(), "awaiter cleanup precedes an ordinary C++ suspension") ||
        !check(named_timeout_registration_failure(), "failed named timeout registration retires timer before rethrow") ||
        !check(registration_failure_then_other_waits(), "caught registration failure followed by other wait registrations") ||
        !check(factory_issues_fresh_generation(), "factory replaces capabilities while copies compete") ||
        !check(worker_competitors(), "worker payloads are published once on runner") ||
        !check(inline_and_registration_failure(), "inline and failed registration") ||
        !check(stale_and_canceled(), "stale generations and cancellation") ||
        !check(publication_can_release_owner(), "publication retains frame during owner release") ||
        !check(shutdown_and_late_callbacks(), "shutdown and late callback") ||
        !check(stop_callback_can_reset_owner(), "stop callback can reset the owning task") ||
        !check(native_parent_resume_can_release_owner(), "resumed native parent retains execution ownership") ||
        !check(rejected_payload_can_reenter_scheduler(), "rejected payload destruction can submit another completion") ||
        !check(deadline_arbitration(90), "on-time admission survives delayed delivery") ||
        !check(deadline_arbitration(100), "admission exactly at deadline times out") ||
        !check(deadline_arbitration(200), "late admission drains input while preserving timeout") ||
        !check(deadline_arbitration(100, true), "timer wins before callback") ||
        !check(deadline_arbitration(200, false, true), "already-ready value wins expired deadline") ||
        !check(cancel_admitted_callback_preserves_timeout(false), "canceling admitted value preserves pending timeout") ||
        !check(cancel_admitted_callback_preserves_timeout(true), "canceling admitted value preserves already-due timeout") ||
        !check(reference_arguments_are_owned(), "queued callback arguments own their values") ||
        !check(blocking_external_completion(0), "blocking fixture waits for an external callback without adoption") ||
        !check(blocking_external_completion(1), "worker cancellation wakes blocking fixture") ||
        !check(blocking_external_completion(2), "retiring the last callback wakes blocking fixture")) {
        return 1;
    }
    gentest::detail::register_cases(std::span<const gentest::Case>(kCases));
    return gentest::run_all_tests(argc, argv);
} catch (const std::exception &error) {
    (void)std::fprintf(stderr, "async completion regression threw: %s\n", error.what());
    return 1;
} catch (...) {
    (void)std::fprintf(stderr, "async completion regression threw an unknown exception\n");
    return 1;
}
