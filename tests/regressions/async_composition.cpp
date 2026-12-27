#include "../../src/async_scheduler_core.h"
#include "../support/context_proof_support.h"
#include "gentest/detail/runtime_context.h"
#include "gentest/runner.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <coroutine>
#include <cstdio>
#include <functional>
#include <latch>
#include <limits>
#include <memory>
#include <optional>
#include <ranges>
#include <ratio>
#include <source_location>
#include <stdexcept>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace std::chrono_literals;
using TimePoint = std::chrono::steady_clock::time_point;
using Token     = gentest::detail::AsyncScheduler::WaiterTokenPtr;

struct ManualClock {
    static inline std::chrono::milliseconds::rep milliseconds = 0;
    static auto                                  now() noexcept -> TimePoint { return TimePoint{std::chrono::milliseconds{milliseconds}}; }
};

class Scheduler final : public gentest::detail::AsyncScheduler {
  public:
    Scheduler() : core_({}, &ManualClock::now) { ManualClock::milliseconds = 0; }
    ~Scheduler() override {
        deactivate();
        core_.cancel_all();
    }

    void post(std::coroutine_handle<> handle) override { core_.post(handle); }
    void yield_at(std::coroutine_handle<> handle, const std::source_location &loc) override { core_.yield(handle, loc); }
    auto frame_for(std::coroutine_handle<> handle) const -> gentest::detail::AsyncFramePtr override { return core_.frame_for(handle); }
    void prepare_transfer(const gentest::detail::AsyncFramePtr &frame) override {
        core_.clear_suspend_state(frame);
        gentest::detail::AsyncScheduler::prepare_transfer(frame);
    }
    void begin_wait(std::coroutine_handle<> handle) noexcept override { core_.begin_wait(handle); }
    void post_frame(const gentest::detail::AsyncFramePtr &frame) override { core_.post(frame); }
    auto post_completion(gentest::detail::AsyncCompletion &&completion) -> bool override {
        if (before_completion) {
            before_completion();
        }
        return core_.post_completion(std::move(completion));
    }
    void block(std::coroutine_handle<> handle, std::string reason) override { core_.block(handle, std::move(reason)); }
    void block_at(std::coroutine_handle<> handle, std::string reason, const std::source_location &loc) override {
        blocked_at.push_back(loc);
        core_.block(handle, std::move(reason), loc);
    }
    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
    void attach_child(std::coroutine_handle<> child, std::coroutine_handle<> parent) override { core_.attach_child(child, parent); }
    void attach_child_frame(const gentest::detail::AsyncFramePtr &child, std::coroutine_handle<> parent) override {
        core_.attach_child(child, parent);
    }
    auto make_waiter(std::coroutine_handle<> handle) -> Token override { return core_.make_waiter(handle, control()); }
    void schedule_timer(TimePoint deadline, const Token &token) override { timers_.emplace_back(deadline, token); }
    void cancel_waiters(std::coroutine_handle<> handle) noexcept override { core_.cancel_waiters(handle); }

    // The newest timer, so a wait that starts again is found by its deadline too.
    auto timer_at(TimePoint deadline) const -> Token {
        const auto newest = std::views::reverse(timers_);
        const auto timer  = std::ranges::find(newest, deadline, [](const auto &entry) { return entry.first; });
        return timer == newest.end() ? Token{} : timer->second;
    }

    void start(gentest::detail::AsyncTask &task) {
        task.set_scheduler(this);
        core_.register_frame(0, task.frame());
        core_.post(task.frame());
    }
    auto step() -> bool {
        gentest::detail::AsyncSchedulerScope scope(this);
        if (auto ready = core_.pop_ready()) {
            (void)ready.resume();
            return true;
        }
        return false;
    }
    void pump() {
        while (step()) {}
    }
    void cancel_all() { core_.cancel_all(); }

    std::function<void()>             before_completion;
    std::vector<std::source_location> blocked_at;
    void                              advance(std::chrono::milliseconds milliseconds) {
        ManualClock::milliseconds = milliseconds.count();
        for (const auto &[deadline, token] : timers_) {
            if (deadline <= ManualClock::now()) {
                token->post();
            }
        }
    }

  private:
    gentest::runner::AsyncSchedulerCore      core_;
    std::vector<std::pair<TimePoint, Token>> timers_;
};

void require(bool condition, const char *message) {
    if (!condition) {
        throw std::runtime_error(message);
    }
}

template <typename T> void requireDone(gentest::awaitable<T> &task) {
    require(task.handle().done(), "operation did not finish");
    if (task.exception()) {
        std::rethrow_exception(task.exception());
    }
}

void pendingTimerDoesNotBlockYieldingSibling() {
    require(gentest::async::sleep_until(TimePoint::min()).await_ready(), "expired timer should not suspend");

    std::vector<std::string> order;
    auto                     sleeper = [&]() -> gentest::awaitable<> {
        // Expiry is controlled by the test scheduler, without a wall-clock race.
        co_await gentest::async::sleep_until(TimePoint::max());
        order.emplace_back("timer");
    };
    auto yielder = [&]() -> gentest::awaitable<> {
        co_await gentest::async::yield();
        order.emplace_back("yield");
    };
    auto      timer_task = sleeper();
    auto      yield_task = yielder();
    Scheduler scheduler;
    scheduler.start(timer_task);
    scheduler.start(yield_task);

    require(scheduler.step(), "timer coroutine was not initially ready");
    require(!timer_task.handle().done() && order.empty(), "pending timer did not suspend");
    require(scheduler.step(), "pending timer prevented a sibling from starting");
    require(!yield_task.handle().done() && order.empty(), "yield did not suspend the sibling");
    require(scheduler.step(), "yielded sibling was not ready to resume");

    requireDone(yield_task);
    require(!timer_task.handle().done(), "pending timer resumed before expiry");
    require(order == std::vector<std::string>{"yield"}, "pending timer prevented a sibling yield from resuming");
    require(!scheduler.step(), "pending timer was queued before expiry");

    // Deliver only the registered timer, after the sibling has completed.
    auto timer = scheduler.timer_at(TimePoint::max());
    require(timer && timer->active(), "sleep did not register an active timer");
    timer->post();
    scheduler.pump();

    requireDone(timer_task);
    require(order == std::vector<std::string>{"yield", "timer"}, "timer did not resume after the yielding sibling");
}

struct ImmovableReady {
    explicit ImmovableReady(int value) : value(value) {}
    ImmovableReady(const ImmovableReady &) = delete;
    ImmovableReady(ImmovableReady &&)      = delete;

    auto await_ready() const noexcept -> bool { return true; }
    void await_suspend(std::coroutine_handle<>) const noexcept {}
    auto await_resume() const noexcept -> int { return value; }

    int value;
};

struct MemberAwaitable {
    unsigned &lookups;
    auto      operator co_await()      &&-> ImmovableReady {
        ++lookups;
        return ImmovableReady{7};
    }
};

struct FreeAwaitable {
    unsigned &lookups;
};
auto operator co_await(FreeAwaitable &&awaitable) -> ImmovableReady {
    ++awaitable.lookups;
    return ImmovableReady{11};
}

struct MoveOnlyReady {
    std::unique_ptr<int> value;
    auto                 await_ready() const noexcept -> bool { return true; }
    void                 await_suspend(std::coroutine_handle<>) const noexcept {}
    auto                 await_resume() -> std::unique_ptr<int> { return std::move(value); }
};

struct MoveReferenceReady {
    std::unique_ptr<int> value;
    auto                 await_ready() const noexcept -> bool { return true; }
    void                 await_suspend(std::coroutine_handle<>) const noexcept {}
    auto                 await_resume() noexcept -> std::unique_ptr<int>                 &&{ return std::move(value); }
};

struct ReferenceReady {
    std::string &value;
    auto         await_ready() const noexcept -> bool { return true; }
    void         await_suspend(std::coroutine_handle<>) const noexcept {}
    auto         await_resume() const noexcept -> std::string         &{ return value; }
};

auto voidValue() -> gentest::awaitable<> { co_return; }

void emptyCompositionIsImmediatelyReady() {
    // An empty join needs neither a scheduler nor a suspension to produce its result.
    auto empty = gentest::async::when_all();
    require(empty.await_ready(), "empty when_all must be immediately ready");

    auto result = empty.await_resume();
    static_assert(std::is_same_v<decltype(result), std::tuple<>>);
    require(result == std::tuple<>{}, "empty when_all must return an empty tuple");
}

// when_all/when_any report the awaiting line, like wait_for, instead of a
// location inside the gentest header that implements them.
void compositionsCaptureCallerLocation() {
    std::source_location expected_all;
    std::source_location expected_any;
    std::source_location expected_timed;
    auto                 operation = [&]() -> gentest::awaitable<> {
        // clang-format off
        expected_all = std::source_location::current(); (void)co_await gentest::async::when_all(gentest::async::yield(), voidValue());
        expected_any = std::source_location::current(); (void)co_await gentest::async::when_any(gentest::async::yield(), gentest::async::yield());
        expected_timed = std::source_location::current(); (void)co_await gentest::async::wait_for(gentest::async::yield(), std::chrono::hours(1));
        // clang-format on

        // A composition passed as the only input stays an input.
        auto nested = co_await gentest::async::when_all(gentest::async::when_all(voidValue(), voidValue()));
        static_assert(std::is_same_v<decltype(nested), std::tuple<std::tuple<std::monostate, std::monostate>>>);
        auto inner  = gentest::async::when_all(voidValue());
        auto joined = co_await gentest::async::when_all(inner);
        static_assert(std::is_same_v<decltype(joined), std::tuple<std::tuple<std::monostate>>>);
        auto raced = co_await gentest::async::when_any(gentest::async::when_any(voidValue()));
        static_assert(std::is_same_v<decltype(raced), std::variant<std::variant<std::monostate>>>);
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);

    const auto reported = [&](const std::source_location &expected) {
        return std::ranges::any_of(scheduler.blocked_at, [&](const std::source_location &actual) {
            return actual.line() == expected.line() && std::string_view(actual.file_name()) == expected.file_name();
        });
    };
    require(std::string_view(expected_all.file_name()).ends_with("async_composition.cpp"), "probe location is not this file");
    require(reported(expected_timed), "wait_for lost its caller location");
    require(reported(expected_all), "when_all reported a location other than its caller");
    require(reported(expected_any), "when_any reported a location other than its caller");
    for (const auto &location : scheduler.blocked_at) {
        require(!std::string_view(location.file_name()).ends_with("async_composition.h"),
                "a composition reported a location inside the gentest header");
    }
}

// Awaiting a future directly reports the awaiting line, inside a composition the
// composition's line, and an explicit wait() keeps the line it was created on.
void futuresCaptureCallerLocation() {
    gentest::async::promise<int>  value;
    gentest::async::promise<void> done;
    gentest::async::promise<int>  joined;
    gentest::async::promise<int>  named;
    std::source_location          expected_value;
    std::source_location          expected_void;
    std::source_location          expected_joined;
    std::source_location          expected_named;
    auto                          operation = [&]() -> gentest::awaitable<> {
        auto value_future  = value.get_future();
        auto done_future   = done.get_future();
        auto joined_future = joined.get_future();
        auto named_future  = named.get_future();
        // clang-format off
        expected_value = std::source_location::current(); (void)co_await value_future;
        expected_void = std::source_location::current(); co_await std::move(done_future);
        expected_joined = std::source_location::current(); (void)co_await gentest::async::when_all(std::move(joined_future), voidValue());
        expected_named = std::source_location::current(); auto wait = named_future.wait();
        // clang-format on
        (void)co_await wait;
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);

    const auto latest = [&](const std::source_location &expected) {
        require(!scheduler.blocked_at.empty(), "future did not suspend");
        const auto &actual = scheduler.blocked_at.back();
        return actual.line() == expected.line() && std::string_view(actual.file_name()) == expected.file_name();
    };
    scheduler.pump();
    require(latest(expected_value), "future<T> reported a location other than its co_await");
    value.set_value(1);
    scheduler.pump();
    require(latest(expected_void), "future<void> reported a location other than its co_await");
    done.set_value();
    scheduler.pump();
    require(latest(expected_joined), "a joined future reported a location other than its composition");
    joined.set_value(2);
    scheduler.pump();
    require(latest(expected_named), "an explicit wait() lost its own location");
    named.set_value(3);
    scheduler.pump();
    requireDone(task);
}

void readyFormsAndOwningResults() {
    auto operation = []() -> gentest::awaitable<> {
        unsigned       member_lookups = 0;
        unsigned       free_lookups   = 0;
        ImmovableReady borrowed{3};
        std::string    original = "owned result";
        auto           inputs   = gentest::async::when_all(borrowed, MemberAwaitable{member_lookups}, FreeAwaitable{free_lookups},
                                                           MoveOnlyReady{std::make_unique<int>(19)}, ReferenceReady{original}, voidValue());
        auto           values   = co_await inputs;
        static_assert(std::is_same_v<decltype(values), std::tuple<int, int, int, std::unique_ptr<int>, std::string, std::monostate>>);
        original = "changed after completion";
        require(std::get<0>(values) == 3 && std::get<1>(values) == 7 && std::get<2>(values) == 11, "awaiter lookup lost a value");
        require(*std::get<3>(values) == 19 && std::get<4>(values) == "owned result", "composition results do not own their values");
        require(member_lookups == 1 && free_lookups == 1, "operator co_await evaluated more than once");
        require(borrowed.value == 3, "borrowed immovable operand was changed");

        auto empty = co_await gentest::async::when_all();
        static_assert(std::is_same_v<decltype(empty), std::tuple<>>);
        auto winner = co_await gentest::async::when_any(MoveOnlyReady{std::make_unique<int>(23)}, voidValue());
        require(winner.index() == 0 && *std::get<0>(winner) == 23, "ready winner lost its move-only result");
        auto timed = co_await gentest::async::wait_for(MoveReferenceReady{std::make_unique<int>(31)}, 1h);
        static_assert(std::is_same_v<decltype(timed), gentest::async::wait_result<std::unique_ptr<int>>>);
        require(timed.ready() && *std::move(timed).value() == 31, "wait_for did not own an rvalue-reference result");
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
}

struct ResourceReady {
    std::shared_ptr<int> resource;
    auto                 await_ready() const noexcept -> bool { return true; }
    void                 await_suspend(std::coroutine_handle<>) const noexcept {}
    auto                 await_resume() const noexcept -> int { return *resource; }
};

struct SharedResultReady {
    std::shared_ptr<int> resource;
    auto                 await_ready() const noexcept -> bool { return true; }
    void                 await_suspend(std::coroutine_handle<>) const noexcept {}
    auto                 await_resume() noexcept -> std::shared_ptr<int> { return std::move(resource); }
};

struct ThrowOnSecondMove {
    explicit ThrowOnSecondMove(unsigned &count) : moves(&count) {}
    ThrowOnSecondMove(const ThrowOnSecondMove &) = delete;
    // Deliberately fail result extraction to verify cleanup of joined payloads.
    // NOLINTNEXTLINE(bugprone-exception-escape,performance-noexcept-move-constructor)
    ThrowOnSecondMove(ThrowOnSecondMove &&other) : moves(other.moves) {
        if (++*moves == 2) {
            throw std::runtime_error("selected result move");
        }
    }
    unsigned *moves;
};

struct ThrowingResultReady {
    unsigned &moves;
    auto      await_ready() const noexcept -> bool { return true; }
    void      await_suspend(std::coroutine_handle<>) const noexcept {}
    auto      await_resume() const -> ThrowOnSecondMove { return ThrowOnSecondMove{moves}; }
};

void namedCompositionReleasesInputs() {
    auto operation = []() -> gentest::awaitable<> {
        auto               resource = std::make_shared<int>(37);
        std::weak_ptr<int> lifetime = resource;
        auto               named    = gentest::async::when_any(ResourceReady{std::move(resource)}, voidValue());
        require(!lifetime.expired(), "named composition did not own its rvalue input");
        auto winner = co_await named;
        require(winner.index() == 0 && std::get<0>(winner) == 37, "named composition lost its result");
        require(lifetime.expired(), "named composition retained completed awaiter resources");
        co_await gentest::async::yield();
        require(lifetime.expired(), "completed input resources survived unrelated suspension");

        auto               losing_resource = std::make_shared<int>(41);
        std::weak_ptr<int> losing_lifetime = losing_resource;
        auto               second_race     = gentest::async::when_any(voidValue(), SharedResultReady{std::move(losing_resource)});
        auto               second_winner   = co_await second_race;
        require(second_winner.index() == 0, "ready void awaitable failed to win its race");
        require(losing_lifetime.expired(), "named composition retained a losing result payload after joining");

        unsigned           moves             = 0;
        auto               throwing_loser    = std::make_shared<int>(43);
        std::weak_ptr<int> throwing_lifetime = throwing_loser;
        auto throwing_race = gentest::async::when_any(ThrowingResultReady{moves}, SharedResultReady{std::move(throwing_loser)});
        bool caught        = false;
        try {
            (void)co_await throwing_race;
        } catch (const std::runtime_error &error) { caught = std::string_view(error.what()) == "selected result move"; }
        require(caught && moves == 2, "selected result extraction did not exercise the throwing move");
        require(throwing_lifetime.expired(), "throwing result extraction retained a joined loser payload");
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
}

struct Source {
    gentest::async::continuation_handle next;
    std::function<bool(int)>            callback;
    unsigned                            started   = 0;
    unsigned                            published = 0;
    unsigned                            consumed  = 0;
};

enum class Suspension { Void, Bool, Handle };

template <Suspension Form> struct Receive {
    Source &source;
    int     value = 0;

    auto                             await_ready() const noexcept -> bool { return false; }
    template <typename Promise> auto await_suspend(std::coroutine_handle<Promise> parent) {
        ++source.started;
        source.next     = parent.promise().make_continuation();
        source.callback = gentest::async::bind_continuation<int>(source.next, [this](int result) noexcept {
            value = result;
            ++source.published;
        });
        if constexpr (Form == Suspension::Bool) {
            return true;
        } else if constexpr (Form == Suspension::Handle) {
            return std::noop_coroutine();
        }
    }
    auto await_resume() -> int {
        ++source.consumed;
        return value;
    }
};

struct FalseWait {
    auto await_ready() const noexcept -> bool { return false; }
    auto await_suspend(std::coroutine_handle<>) const noexcept -> bool { return false; }
    auto await_resume() const noexcept -> int { return 29; }
};

void suspensionFormsAndOrderedJoin() {
    Source                                        first, second, third;
    std::optional<std::tuple<int, int, int, int>> output;
    auto                                          operation = [](Source &a, Source &b, Source &c, auto &result) -> gentest::awaitable<> {
        result = co_await gentest::async::when_all(Receive<Suspension::Void>{.source = a}, Receive<Suspension::Bool>{.source = b},
                                                   Receive<Suspension::Handle>{.source = c}, FalseWait{});
    };
    auto      task = operation(first, second, third, output);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    require(first.started == 1 && second.started == 1 && third.started == 1, "when_all did not start every input");
    require(!task.handle().done() && !output, "when_all finished before its inputs");

    require(third.callback(31) && second.callback(17), "ordinary completion was rejected");
    scheduler.pump();
    require(!task.handle().done() && !output, "when_all failed to join its first input");
    require(first.callback(5), "first input completion was rejected");
    scheduler.pump();
    requireDone(task);
    require(output == std::tuple{5, 17, 31, 29}, "when_all changed argument order");
    require(!first.callback(99) && !second.callback(99) && !third.callback(99), "completed inputs retained live callbacks");
    scheduler.pump();
    require(first.published == 1 && second.published == 1 && third.published == 1, "late callback republished into finished storage");
}

enum class OwnerRelease { Resume, Publish, FalseSuspend, SelfTransfer, ThrowSuspend };

template <OwnerRelease Mode> struct ReleaseGroupOwner {
    Source                &source;
    std::shared_ptr<int>   resource;
    std::function<void()> &release;
    bool                  &consumed;

    auto                             await_ready() const noexcept -> bool { return false; }
    template <typename Promise> auto await_suspend(std::coroutine_handle<Promise> parent) {
        ++source.started;
        if constexpr (Mode == OwnerRelease::Resume || Mode == OwnerRelease::Publish) {
            source.next     = parent.promise().make_continuation();
            source.callback = gentest::async::bind_continuation<int>(source.next, [this](int value) noexcept {
                if constexpr (Mode == OwnerRelease::Publish) {
                    release();
                }
                *resource = value;
                ++source.published;
            });
            return true;
        } else {
            release();
            *resource = 53;
            if constexpr (Mode == OwnerRelease::FalseSuspend) {
                return false;
            } else if constexpr (Mode == OwnerRelease::SelfTransfer) {
                return parent;
            } else {
                throw std::runtime_error("registration failed after releasing group owner");
            }
        }
    }
    auto await_resume() -> int {
        if constexpr (Mode == OwnerRelease::Resume) {
            release();
        }
        consumed = true;
        return *resource;
    }
};

template <OwnerRelease Mode> void groupOwnerReleaseCase(bool abandon_pending = false) {
    Source               source;
    Scheduler            scheduler;
    gentest::awaitable<> parent;
    auto                 resource            = std::make_shared<int>(0);
    std::weak_ptr<int>   lifetime            = resource;
    bool                 retained_in_release = false;
    struct Outcome {
        bool consumed        = false;
        bool parent_returned = false;
    } outcome;
    std::function<void()> release = [&] {
        parent = {};
        scheduler.cancel_all();
        retained_in_release = !lifetime.expired();
    };
    auto operation = [](Source &input, std::shared_ptr<int> hold, std::function<void()> &on_resume,
                        Outcome &progress) -> gentest::awaitable<> {
        auto group = gentest::async::when_all(
            ReleaseGroupOwner<Mode>{.source = input, .resource = std::move(hold), .release = on_resume, .consumed = progress.consumed});
        (void)co_await group;
        progress.parent_returned = true;
    };
    parent                                           = operation(source, std::move(resource), release, outcome);
    std::weak_ptr<gentest::detail::AsyncFrame> frame = parent.frame();
    scheduler.start(parent);
    scheduler.pump();
    require(source.started == 1, "group release fixture did not start its input");

    if constexpr (Mode == OwnerRelease::Resume || Mode == OwnerRelease::Publish) {
        require(!parent.handle().done(), "group release fixture did not suspend");
        if (abandon_pending) {
            parent = {};
            scheduler.cancel_all();
            require(!outcome.consumed && frame.expired() && lifetime.expired(), "abandoned suspended group retained an ownership cycle");
            require(!source.callback(59), "abandoned suspended group retained a live callback");
            return;
        }
        require(source.callback(53), "group input rejected its first result");
        scheduler.pump();
        require(!source.callback(59), "canceled group retained a live late callback");
    }

    require(retained_in_release, "group input storage died inside its registration or extraction callback");
    require(outcome.consumed == (Mode != OwnerRelease::ThrowSuspend && Mode != OwnerRelease::Publish),
            "group input did not finish its expected extraction path");
    require(!outcome.parent_returned && frame.expired() && lifetime.expired(),
            "canceled group resumed its parent or retained state after extraction");
}

void releasingGroupOwnerDuringExtraction() {
    groupOwnerReleaseCase<OwnerRelease::Resume>();
    groupOwnerReleaseCase<OwnerRelease::Publish>();
    groupOwnerReleaseCase<OwnerRelease::FalseSuspend>();
    groupOwnerReleaseCase<OwnerRelease::SelfTransfer>();
    groupOwnerReleaseCase<OwnerRelease::ThrowSuspend>();
    groupOwnerReleaseCase<OwnerRelease::Resume>(true);
}

struct LiveParameter {
    explicit LiveParameter(unsigned &live) : live(live) { ++live; }
    ~LiveParameter() { --live; }
    unsigned &live;
};

auto synchronousChild(std::unique_ptr<LiveParameter> parameter) -> gentest::awaitable<> {
    (void)parameter;
    co_return;
}

auto deepChild(unsigned depth) -> gentest::awaitable<unsigned> {
    if (depth == 0) {
        co_await gentest::async::yield();
        co_return 0;
    }
    co_return 1 + co_await deepChild(depth - 1);
}

void nativeTransferDepthAndSiblingRetirement() {
    auto operation = [](unsigned &live) -> gentest::awaitable<> {
        // Parameter destruction requires frame destruction, so this detects
        // execution guards or scheduler registrations retaining finished siblings.
        for (unsigned index = 0; index != 512; ++index) {
            co_await synchronousChild(std::make_unique<LiveParameter>(live));
            require(live == 0, "completed synchronous child frame survived its co_await expression");
        }
        require(co_await deepChild(16384) == 16384, "deep native transfer chain lost a result");
    };
    unsigned  live = 0;
    auto      task = operation(live);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
    require(live == 0, "native transfer test retained a coroutine parameter");
}

auto throwAfter(gentest::async::event<int> &gate, const char *message) -> gentest::awaitable<int> {
    (void)co_await gate.wait("exception gate");
    throw std::runtime_error(message);
}

void allJoinsBeforeFirstException() {
    gentest::async::event<int> first, second;
    std::string                caught;
    auto                       operation = [](auto &a, auto &b, std::string &message) -> gentest::awaitable<> {
        try {
            (void)co_await gentest::async::when_all(throwAfter(a, "first input"), throwAfter(b, "first completion"));
        } catch (const std::runtime_error &error) { message = error.what(); }
    };
    auto      task = operation(first, second, caught);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    second.set("exception gate", 1);
    scheduler.pump();
    require(!task.handle().done() && caught.empty(), "when_all propagated an error before joining every input");
    first.set("exception gate", 1);
    scheduler.pump();
    requireDone(task);
    require(caught == "first completion", "when_all changed the first observed exception");
}

struct Cleanup {
    gentest::async::event<int> work;
    gentest::async::event<int> finish;
    bool                       stopped = false;
    bool                       cleaned = false;
};

auto cancellableChild(Cleanup &state) -> gentest::awaitable<int> {
    try {
        (void)co_await state.work.wait("pending work");
        throw std::runtime_error("canceled work completed normally");
    } catch (const gentest::async::operation_cancelled &) { state.stopped = true; }

    // Cleanup must survive the inherited stop request, and the parent must join it.
    (void)co_await state.finish.wait("cleanup", std::stop_token{});
    state.cleaned = true;
    co_return 101;
}

void anyCancelsAndJoinsWithoutChangingWinner() {
    Source                                first;
    Cleanup                               loser;
    std::optional<std::variant<int, int>> output;
    auto                                  operation = [](Source &winner, Cleanup &other, auto &result) -> gentest::awaitable<> {
        result = co_await gentest::async::when_any(Receive<Suspension::Void>{.source = winner}, cancellableChild(other));
    };
    auto      task = operation(first, loser, output);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    require(first.started == 1 && !loser.stopped, "race did not start its operands");
    require(first.callback(47), "winner completion was rejected");
    scheduler.pump();
    require(loser.stopped && !loser.cleaned && !task.handle().done() && !output, "when_any did not cancel and join loser cleanup");
    loser.finish.set("cleanup", 1);
    scheduler.pump();
    requireDone(task);
    require(loser.cleaned && output && output->index() == 0 && std::get<0>(*output) == 47, "loser cleanup replaced the winner");
    require(!first.callback(91), "race winner callback remained active after join");
}

void anyKeepsFirstExceptionThroughCleanup() {
    gentest::async::event<int> fail;
    Cleanup                    loser;
    std::string                caught;
    auto                       operation = [](auto &failure, Cleanup &other, std::string &message) -> gentest::awaitable<> {
        try {
            (void)co_await gentest::async::when_any(throwAfter(failure, "race failure"), cancellableChild(other));
        } catch (const std::runtime_error &error) { message = error.what(); }
    };
    auto      task = operation(fail, loser, caught);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    fail.set("exception gate", 1);
    scheduler.pump();
    require(loser.stopped && caught.empty() && !task.handle().done(), "race exception escaped before loser cleanup");
    loser.finish.set("cleanup", 1);
    scheduler.pump();
    requireDone(task);
    require(loser.cleaned && caught == "race failure", "race lost the winning exception");
}

void timeoutCancelsAndJoins() {
    Cleanup                                    child;
    std::optional<gentest::async::wait_status> status;
    auto                                       operation = [](Cleanup &state, auto &outcome) -> gentest::awaitable<> {
        auto result = co_await gentest::async::timeout_detail::timeout_awaitable<gentest::awaitable<int>, ManualClock>{
            cancellableChild(state), TimePoint{100ms}, std::source_location::current()};
        outcome = result.status();
    };
    auto      task = operation(child, status);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    scheduler.advance(100ms);
    scheduler.pump();
    require(child.stopped && !child.cleaned && !task.handle().done() && !status, "timeout did not wait for child cleanup");
    child.finish.set("cleanup", 1);
    scheduler.pump();
    requireDone(task);
    require(child.cleaned && status == gentest::async::wait_status::timeout, "late child result replaced timeout");
}

void timeoutPreservesCleanupFailure() {
    gentest::test_support::ActiveProofContext context("timeout cleanup");
    auto                                      child = []() -> gentest::awaitable<> {
        gentest::async::event<int> work;
        try {
            (void)co_await work.wait("pending work");
        } catch (const gentest::async::operation_cancelled &) { gentest::fail("cleanup failed"); }
    };
    auto operation = [&]() -> gentest::awaitable<> {
        auto result = co_await gentest::async::timeout_detail::timeout_awaitable<gentest::awaitable<>, ManualClock>{
            child(), TimePoint{100ms}, std::source_location::current()};
        require(result.timed_out(), "cleanup failure replaced the timeout result");
    };

    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    require(!task.handle().done(), "timeout cleanup child did not suspend before its deadline");

    scheduler.advance(100ms);
    scheduler.pump();
    requireDone(task);
    const auto events = context.snapshot();
    require(events.event_kinds == std::vector<char>{'F'} && events.event_lines == std::vector<std::string>{"FAIL() :: cleanup failed"},
            "timeout lost or duplicated the cleanup failure");
}

void timeoutCancelsSleepTimer() {
    std::optional<gentest::async::wait_status> status;
    unsigned                                   completions = 0;
    auto                                       operation   = [](auto &outcome, unsigned &completed) -> gentest::awaitable<> {
        // The sleep stays pending independently of host load; the outer clock is manual.
        auto result = co_await gentest::async::timeout_detail::timeout_awaitable<gentest::async::sleep_awaitable, ManualClock>{
            gentest::async::sleep_until(TimePoint::max()), TimePoint{100ms}, std::source_location::current()};
        outcome = result.status();
        ++completed;
    };
    auto      task = operation(status, completions);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();

    auto inner = scheduler.timer_at(TimePoint::max());
    require(inner && inner->active() && !task.handle().done() && !status, "inner sleep timer did not register before timeout");

    scheduler.advance(100ms);
    scheduler.pump();
    requireDone(task);
    require(status == gentest::async::wait_status::timeout && completions == 1, "sleep timeout did not join exactly once");
    require(!inner->active(), "timeout left its inner sleep timer active");

    // A canceled timer must neither admit publication nor resume a finished frame.
    unsigned publications = 0;
    require(!inner->try_invoke([&publications]() noexcept { ++publications; }), "canceled sleep timer accepted a late completion");
    inner->post();
    scheduler.pump();
    requireDone(task);
    require(publications == 0 && completions == 1 && status == gentest::async::wait_status::timeout,
            "late sleep timer changed the joined timeout");
}

void directFutureAndExpiredDeadline() {
    auto operation = []() -> gentest::awaitable<> {
        gentest::async::promise<std::unique_ptr<int>> ready;
        ready.set_value(std::make_unique<int>(61));
        auto result = co_await gentest::async::wait_for(ready.get_future(), -1ms);
        require(result.ready() && *std::move(result).value() == 61, "ready direct future lost to an expired deadline");

        // Expired pending inputs are never subscribed and remain available.
        gentest::async::promise<int> promise;
        auto                         future  = promise.get_future();
        auto                         timeout = co_await gentest::async::wait_for(future, -1ms);
        require(timeout.timed_out(), "pending direct future ignored an expired deadline");
        promise.set_value(67);
        require(co_await future == 67, "timed-out future consumed its producer value");

        Source source;
        auto   expired = co_await gentest::async::wait_for(Receive<Suspension::Bool>{.source = source}, -1ms);
        require(expired.timed_out() && source.started == 0, "expired ordinary awaiter was registered");
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
}

void ordinaryCompletionDeadlineReceipt() {
    for (const auto received : {90ms, 100ms, 200ms}) {
        Source                                          source;
        std::optional<gentest::async::wait_result<int>> output;
        auto                                            operation = [](Source &input, auto &result) -> gentest::awaitable<> {
            result = co_await gentest::async::timeout_detail::timeout_awaitable<Receive<Suspension::Void>, ManualClock>{
                Receive<Suspension::Void>{.source = input}, TimePoint{100ms}, std::source_location::current()};
        };
        auto      task = operation(source, output);
        Scheduler scheduler;
        scheduler.start(task);
        scheduler.pump();
        require(source.started == 1 && !task.handle().done(), "ordinary timeout input did not register");

        // Admission time decides the result even when delivery and timer handling are delayed.
        ManualClock::milliseconds = received.count();
        require(source.callback(79), "ordinary timeout input rejected its first completion");
        scheduler.advance(300ms);
        scheduler.pump();
        requireDone(task);
        if (!output) {
            throw std::runtime_error("ordinary timeout failed to produce an outcome");
        }
        require(output->ready() == (received < 100ms), "ordinary timeout used delivery time or accepted the deadline boundary");
        if (output->ready()) {
            require(output->value() == 79, "on-time ordinary completion lost its value");
        }
        require(source.published == 1 && source.consumed == 1, "timeout did not join admitted ordinary completion");
        require(!source.callback(83), "timeout left a live ordinary callback after joining");
    }
}

void unboundedDeadlinesSaturate() {
    using Clock   = std::chrono::steady_clock;
    using Seconds = std::chrono::time_point<Clock, std::chrono::seconds>;
    namespace dd  = gentest::async::deadline_detail;
    static_assert(dd::saturating_clock_duration(std::chrono::hours::max()) == Clock::duration::max());
    static_assert(dd::saturating_clock_duration(std::chrono::hours::min()) == Clock::duration::min());
    static_assert(dd::saturating_clock_duration(std::chrono::seconds{5}) == std::chrono::seconds{5});
    static_assert(dd::saturating_clock_duration(-3ms) == -3ms);
    static_assert(dd::saturating_clock_duration(std::chrono::duration<double>{std::numeric_limits<double>::infinity()}) ==
                  Clock::duration::max());
    static_assert(dd::saturating_clock_duration(std::chrono::duration<double>{-std::numeric_limits<double>::infinity()}) ==
                  Clock::duration::min());
    static_assert(dd::saturating_clock_duration(std::chrono::duration<unsigned long long, std::ratio<3600>>::max()) ==
                  Clock::duration::max());
    static_assert(dd::deadline_at(Seconds::max()) == Clock::time_point::max());
    static_assert(dd::deadline_at(Seconds::min()) == Clock::time_point::min());
    static_assert(dd::saturating_add(Clock::time_point::max() - 1ns, 1h) == Clock::time_point::max());
    static_assert(dd::saturating_add(Clock::time_point::min() + 1ns, -1h) == Clock::time_point::min());

    // Unbounded sleeps must not be ready immediately (overflow used to put the deadline in the past).
    require(!gentest::async::sleep_for(std::chrono::hours::max()).await_ready(), "sleep_for(hours::max()) was immediately ready");
    require(!gentest::async::sleep_until(Seconds::max()).await_ready(), "sleep_until(max) was immediately ready");

    gentest::async::promise<int> first;
    gentest::async::promise<int> second;
    std::vector<int>             values;
    auto waiting = [](gentest::async::promise<int> &a, gentest::async::promise<int> &b, std::vector<int> &out) -> gentest::awaitable<> {
        auto by_duration = co_await gentest::async::wait_for(a.get_future(), std::chrono::hours::max());
        require(by_duration.ready(), "wait_for(hours::max()) timed out");
        out.push_back(std::move(by_duration).value());
        auto by_deadline = co_await gentest::async::wait_until(b.get_future(), Seconds::max());
        require(by_deadline.ready(), "wait_until(max) timed out");
        out.push_back(std::move(by_deadline).value());
    };
    auto producing = [](gentest::async::promise<int> &target, int value) -> gentest::awaitable<> {
        target.set_value(value);
        co_return;
    };
    auto      waiter = waiting(first, second, values);
    Scheduler scheduler;
    scheduler.start(waiter);
    scheduler.pump();
    require(!waiter.handle().done(), "wait_for(hours::max()) completed before its input");
    auto produce_first = producing(first, 41);
    scheduler.start(produce_first);
    scheduler.pump();
    requireDone(produce_first);
    require(!waiter.handle().done(), "wait_until(max) completed before its input");
    auto produce_second = producing(second, 43);
    scheduler.start(produce_second);
    scheduler.pump();
    requireDone(produce_second);
    requireDone(waiter);
    require(values == std::vector<int>{41, 43}, "unbounded waits lost their values");
}

void pendingFutureTimeoutPreservesValue() {
    gentest::async::promise<int>               producer;
    auto                                       future = producer.get_future();
    std::optional<gentest::async::wait_status> status;
    auto                                       operation = [](auto &input, auto &outcome) -> gentest::awaitable<> {
        auto result = co_await gentest::async::timeout_detail::timeout_awaitable<decltype((input)), ManualClock>{
            input, TimePoint{100ms}, std::source_location::current()};
        outcome = result.status();
    };
    auto      task = operation(future, status);
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    require(!task.handle().done(), "future timeout did not suspend");
    scheduler.advance(100ms);
    scheduler.pump();
    requireDone(task);
    require(status == gentest::async::wait_status::timeout, "pending future did not time out");
    producer.set_value(71);
    auto consume = [](auto &input) -> gentest::awaitable<int> { co_return co_await input; };
    auto second  = consume(future);
    scheduler.start(second);
    scheduler.pump();
    requireDone(second);
    require(second.await_resume() == 71, "canceled future waiter consumed a later producer value");
}

void eventPublicationDuringTimeout() {
    gentest::async::event<int> events;
    auto first     = [&]() -> gentest::awaitable<> { require(co_await events.wait("reply") == 17, "first waiter lost the event"); };
    auto wait      = events.wait("reply");
    auto operation = [&]() -> gentest::awaitable<> {
        using Bounded = gentest::async::timeout_detail::timeout_awaitable<decltype(wait) &, ManualClock>;
        auto result   = co_await Bounded{wait, TimePoint{100ms}, std::source_location::current()};
        require(result.timed_out(), "a late event beat the elapsed deadline");
        require(co_await wait == 17, "reusing the timed-out wait lost the event");
    };

    auto      listener = first();
    auto      task     = operation();
    Scheduler first_scheduler;
    Scheduler scheduler;
    first_scheduler.start(listener);
    first_scheduler.pump();
    scheduler.start(task);
    scheduler.pump();
    require(!listener.handle().done() && !task.handle().done(), "event waits did not suspend");

    // Pause publication after set() detaches both waiters. The second scheduler
    // can then time out and reuse its wait before the stale post reaches it.
    std::latch        detached{1};
    std::atomic<bool> release{false};
    first_scheduler.before_completion = [&] {
        detached.count_down();
        // Keep the stale write unordered with the retry for ThreadSanitizer.
        while (!release.load(std::memory_order_relaxed)) {
            std::this_thread::yield();
        }
    };
    scheduler.advance(100ms);
    std::jthread producer([&] { events.set("reply", 17); });
    detached.wait();
    scheduler.pump();
    release.store(true, std::memory_order_relaxed);
    producer.join();

    first_scheduler.pump();
    requireDone(listener);
    requireDone(task);
}

// A wait object that a deadline cancelled is not spent: awaiting it again waits again.
void cancelledWaitsCanBeAwaitedAgain() {
    using Timeout = gentest::async::wait_status;
    gentest::async::event<int>                 events;
    gentest::async::promise<int>               producer;
    std::vector<Timeout>                       statuses;
    std::vector<int>                           values;
    std::optional<gentest::async::future<int>> future = producer.get_future();

    const auto bounded = [](auto &wait, std::chrono::milliseconds deadline) {
        return gentest::async::timeout_detail::timeout_awaitable<decltype(wait), ManualClock>{wait, TimePoint{deadline},
                                                                                              std::source_location::current()};
    };
    auto operation = [&]() -> gentest::awaitable<> {
        auto event_wait  = events.wait("reply");
        auto future_wait = future->wait();
        auto sleep_wait  = gentest::async::sleep_until(TimePoint::max());
        statuses.push_back((co_await bounded(event_wait, 100ms)).status());
        statuses.push_back((co_await bounded(future_wait, 200ms)).status());
        statuses.push_back((co_await bounded(sleep_wait, 300ms)).status());

        values.push_back(co_await event_wait);
        values.push_back(co_await future_wait);
        co_await sleep_wait;
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    for (const auto deadline : {100ms, 200ms, 300ms}) {
        scheduler.pump();
        scheduler.advance(deadline);
    }
    scheduler.pump();
    require(statuses == std::vector<Timeout>(3, Timeout::timeout), "bounded waits did not time out");

    events.set("reply", 5);
    scheduler.pump();
    producer.set_value(7);
    scheduler.pump();
    if (task.exception()) {
        std::rethrow_exception(task.exception());
    }
    require(!task.handle().done(), "a retried sleep did not wait again");
    scheduler.timer_at(TimePoint::max())->post();
    scheduler.pump();
    requireDone(task);
    require(values == std::vector<int>{5, 7}, "a retried wait lost its value");
}

// Awaiters that add to a gentest wait usually declare these members const.
template <typename Wait> struct WrappedFuture {
    Wait wait;

    auto await_ready() const -> bool { return wait.await_ready(); }
    void await_suspend(std::coroutine_handle<> handle) { wait.await_suspend(handle); }
    auto await_resume() { return wait.await_resume(); }
};
template <typename Wait> WrappedFuture(Wait) -> WrappedFuture<Wait>;

template <typename Wait> struct WrappedPause {
    Wait wait;

    auto await_ready() const -> bool { return wait.await_ready(); }
    void await_suspend(std::coroutine_handle<> handle) { wait.await_suspend(handle); }
    void await_resume() const { wait.await_resume(); }
};
template <typename Wait> WrappedPause(Wait) -> WrappedPause<Wait>;

void waitsCanBeWrapped() {
    gentest::async::promise<int>  producer;
    gentest::async::promise<void> signal;
    auto                          future   = producer.get_future();
    auto                          signaled = signal.get_future();
    int                           received = 0;

    auto operation = [&]() -> gentest::awaitable<> {
        co_await WrappedPause{gentest::async::yield()};
        co_await WrappedPause{gentest::async::sleep_until(TimePoint::min())};
        co_await WrappedFuture{signaled.wait()};
        received = co_await WrappedFuture{future.wait()};
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    signal.set_value();
    scheduler.pump();
    producer.set_value(7);
    scheduler.pump();
    requireDone(task);
    require(received == 7, "a wrapped wait lost its value");
}

template <typename Operation> auto rejectsReuse(Operation operation) -> bool {
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    require(task.handle().done(), "reused operation did not finish");
    try {
        if (task.exception()) {
            std::rethrow_exception(task.exception());
        }
    } catch (const std::logic_error &) { return true; }
    return false;
}

// Compositions and value-returning coroutines hand over their result once.
void consumedOperationsReportReuse() {
    const auto text = []() -> gentest::awaitable<std::string> { co_return "a value that a second await must not lose"; };

    const auto value = [&]() -> gentest::awaitable<> {
        auto named = text();
        require(!(co_await named).empty(), "first await lost its value");
        (void)co_await named;
    };
    require(rejectsReuse(value), "a second await of an awaitable returned a moved-from value");

    const auto all = [&]() -> gentest::awaitable<> {
        auto named = gentest::async::when_all(text(), voidValue());
        (void)co_await named;
        (void)co_await named;
    };
    require(rejectsReuse(all), "a second await of when_all was not reported");

    const auto any = [&]() -> gentest::awaitable<> {
        auto named = gentest::async::when_any(text(), voidValue());
        (void)co_await named;
        (void)co_await named;
    };
    require(rejectsReuse(any), "a second await of when_any was not reported");

    const auto bounded = []() -> gentest::awaitable<> {
        auto named = gentest::async::wait_for(gentest::async::yield(), 1h);
        require((co_await named).ready(), "bounded yield timed out");
        (void)co_await named;
    };
    require(rejectsReuse(bounded), "a second await of a completed wait_for was not reported");

    const auto expired = []() -> gentest::awaitable<> {
        gentest::async::event<int> events;
        auto                       named = gentest::async::wait_for(events.wait("missing"), -1ms);
        require((co_await named).timed_out(), "expired wait did not time out");
        (void)co_await named;
    };
    require(rejectsReuse(expired), "a second await of a timed out wait_for was not reported");

    // This wait keeps its input alive because its result refers to the event.
    const auto borrowed = []() -> gentest::awaitable<> {
        gentest::async::event<int> events;
        auto                       named  = gentest::async::wait_for(events.wait("reply"), 1h);
        auto                       setter = [&]() -> gentest::awaitable<> {
            events.set("reply", 1);
            co_return;
        };
        (void)co_await gentest::async::when_all(named, setter());
        (void)co_await named;
    };
    require(rejectsReuse(borrowed), "a second await of a wait_for that suspended was not reported");

    const auto ready = []() -> gentest::awaitable<> {
        gentest::async::event<int> events;
        events.set("ready", 9);
        auto named = gentest::async::wait_for(events.wait("ready"), 1h);
        require((co_await named).value() == 9, "a ready event lost its first value");
        (void)co_await named;
    };
    require(rejectsReuse(ready), "a second await of an immediately ready wait_for was not reported");

    const auto concurrent = []() -> gentest::awaitable<> {
        auto named = gentest::async::when_all(gentest::async::yield());
        (void)co_await gentest::async::when_all(named, named);
    };
    require(rejectsReuse(concurrent), "concurrent awaits of a composition were not reported");
}

// A second await that loses nothing keeps working.
void intactResultsCanBeReadAgain() {
    auto operation = []() -> gentest::awaitable<> {
        auto done = voidValue();
        co_await done;
        co_await done;

        auto number = []() -> gentest::awaitable<int> { co_return 3; }();
        require(co_await number == 3 && co_await number == 3, "a completed int coroutine could not be read again");
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
}

template <typename T, typename U>
concept CanReturn = requires(typename gentest::awaitable<T>::promise_type promise, U value) { promise.return_value(value); };

static_assert(CanReturn<std::string, const char *>);
static_assert(!CanReturn<std::vector<int>, int>);

void bracedResultsConvertLikeReturn() {
    struct Aggregate {
        int first  = 0;
        int second = 0;
    };
    auto operation = []() -> gentest::awaitable<> {
        auto empty     = []() -> gentest::awaitable<std::vector<int>> { co_return {}; };
        auto pair      = []() -> gentest::awaitable<std::pair<int, std::string>> { co_return {1, "two"}; };
        auto aggregate = []() -> gentest::awaitable<Aggregate> { co_return {.first = 3, .second = 4}; };
        auto moved     = []() -> gentest::awaitable<std::unique_ptr<int>> { co_return std::make_unique<int>(5); };
        require((co_await empty()).empty(), "co_return {} did not value-initialize the result");
        require(co_await pair() == std::pair<int, std::string>{1, "two"}, "co_return lost a braced pair");
        const auto values = co_await aggregate();
        require(values.first == 3 && values.second == 4, "co_return lost designated initializers");
        require(*co_await moved() == 5, "co_return lost a move-only value");
    };
    auto      task = operation();
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
}

void inheritedStopPrecedesReadyBuiltins() {
    auto operation = []() -> gentest::awaitable<> {
        gentest::async::event<int> event;
        event.set("ready", 89);
        bool event_canceled = false;
        try {
            (void)co_await event.wait("ready");
        } catch (const gentest::async::operation_cancelled &) { event_canceled = true; }
        require(event_canceled, "ready event ignored inherited cancellation");
        require(co_await event.wait("ready", std::stop_token{}) == 89, "empty stop override did not preserve ready event value");

        gentest::async::promise<int> promise;
        auto                         future = promise.get_future();
        promise.set_value(97);
        bool future_canceled = false;
        try {
            (void)co_await future;
        } catch (const gentest::async::operation_cancelled &) { future_canceled = true; }
        require(future_canceled, "ready future ignored inherited cancellation");
        require(co_await future.wait(std::stop_token{}) == 97, "empty stop override did not preserve ready future value");

        bool sleep_canceled = false;
        try {
            co_await gentest::async::sleep_for(-1ms);
        } catch (const gentest::async::operation_cancelled &) { sleep_canceled = true; }
        require(sleep_canceled, "elapsed sleep ignored inherited cancellation");
        co_await gentest::async::sleep_for(-1ms, std::stop_token{});

        bool deadline_canceled = false;
        try {
            co_await gentest::async::sleep_until(TimePoint{});
        } catch (const gentest::async::operation_cancelled &) { deadline_canceled = true; }
        require(deadline_canceled, "expired sleep deadline ignored inherited cancellation");
        co_await gentest::async::sleep_until(TimePoint{}, std::stop_token{});
        co_await gentest::async::yield(std::stop_token{});
    };
    std::stop_source stop;
    stop.request_stop();
    auto task = operation();
    task.frame()->set_stop_token(stop.get_token());
    Scheduler scheduler;
    scheduler.start(task);
    scheduler.pump();
    requireDone(task);
}

auto contextChild(gentest::detail::TestContextInfo *expected) -> gentest::awaitable<int> {
    require(gentest::detail::current_test().get() == expected, "composition child started outside owner context");
    co_await gentest::async::yield();
    require(gentest::detail::current_test().get() == expected, "composition child resumed outside owner context");
    co_return 1;
}

void compositionKeepsContext() {
    auto operation = []() -> gentest::awaitable<> {
        auto *context = gentest::detail::current_test().get();
        require(context != nullptr, "blocking runner did not install a context");
        auto all = co_await gentest::async::when_all(contextChild(context), contextChild(context));
        require(std::get<0>(all) + std::get<1>(all) == 2, "context children lost results");
        require(gentest::detail::current_test().get() == context, "composition parent lost owner context");
    };
    std::string error;
    require(gentest::detail::run_async_task_blocking(operation(), "composition context", error), error.c_str());
}

} // namespace

int main() {
    struct Test {
        const char *name;
        void (*run)();
    };
    const Test tests[] = {
        {.name = "pending timer allows sibling yield", .run = &pendingTimerDoesNotBlockYieldingSibling},
        {.name = "empty composition is immediately ready", .run = &emptyCompositionIsImmediatelyReady},
        {.name = "ready forms and owning results", .run = &readyFormsAndOwningResults},
        {.name = "compositions capture caller location", .run = &compositionsCaptureCallerLocation},
        {.name = "futures capture caller location", .run = &futuresCaptureCallerLocation},
        {.name = "event publication during timeout", .run = &eventPublicationDuringTimeout},
        {.name = "cancelled waits can be awaited again", .run = &cancelledWaitsCanBeAwaitedAgain},
        {.name = "waits can be wrapped", .run = &waitsCanBeWrapped},
        {.name = "consumed operations report reuse", .run = &consumedOperationsReportReuse},
        {.name = "intact results can be read again", .run = &intactResultsCanBeReadAgain},
        {.name = "braced results convert like return", .run = &bracedResultsConvertLikeReturn},
        {.name = "named composition releases inputs", .run = &namedCompositionReleasesInputs},
        {.name = "ordinary suspension forms and ordered join", .run = &suspensionFormsAndOrderedJoin},
        {.name = "group owner release during result extraction", .run = &releasingGroupOwnerDuringExtraction},
        {.name = "native transfer depth and completed sibling retirement", .run = &nativeTransferDepthAndSiblingRetirement},
        {.name = "when_all joins before first exception", .run = &allJoinsBeforeFirstException},
        {.name = "when_any cancels, joins, and preserves winner", .run = &anyCancelsAndJoinsWithoutChangingWinner},
        {.name = "when_any preserves first exception through cleanup", .run = &anyKeepsFirstExceptionThroughCleanup},
        {.name = "timeout cancels and joins", .run = &timeoutCancelsAndJoins},
        {.name = "timeout preserves explicit cleanup failures", .run = &timeoutPreservesCleanupFailure},
        {.name = "timeout cancels inner sleep timer", .run = &timeoutCancelsSleepTimer},
        {.name = "direct future and expired deadline", .run = &directFutureAndExpiredDeadline},
        {.name = "ordinary completion deadline receipt", .run = &ordinaryCompletionDeadlineReceipt},
        {.name = "future timeout preserves later value", .run = &pendingFutureTimeoutPreservesValue},
        {.name = "unbounded deadlines saturate", .run = &unboundedDeadlinesSaturate},
        {.name = "ready builtins honor inherited stop and empty override", .run = &inheritedStopPrecedesReadyBuiltins},
        {.name = "composition keeps owning test context", .run = &compositionKeepsContext},
    };
    for (const auto &test : tests) {
        try {
            test.run();
        } catch (const std::exception &error) {
            (void)std::fprintf(stderr, "%s: %s\n", test.name, error.what());
            return 1;
        }
    }
    (void)std::printf("async composition: %zu checks passed\n", std::size(tests));
    return 0;
}
