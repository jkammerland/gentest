#include "gentest/async.h"

#include "async_scheduler_core.h"
#include "gentest/detail/runtime_context.h"
#include "gentest/detail/runtime_support.h"
#include "runner_context_scope.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <fmt/format.h>
#include <fmt/ranges.h>
#include <mutex>
#include <vector>

namespace gentest::detail {
namespace {

thread_local AsyncScheduler  *g_current_async_scheduler   = nullptr;
thread_local AsyncFrame      *g_current_async_frame       = nullptr;
thread_local AsyncFrameScope *g_current_async_frame_scope = nullptr;

enum class BlockingAsyncStatus {
    Completed,
    Blocked,
};

class BlockingAsyncScheduler final : public AsyncScheduler {
  public:
    explicit BlockingAsyncScheduler(std::shared_ptr<TestContextInfo> ctx) : ctx_(std::move(ctx)) {
        adopted_release_wake_ = std::make_shared<TestContextInfo::AdoptedReleaseWake>();
        register_adopted_release_wake(ctx_, adopted_release_wake_);
        core_.set_wake_callback([this] { adopted_release_wake_->notify_one(); });
    }
    ~BlockingAsyncScheduler() override {
        deactivate();
        cancel_all_waiters();
    }

    void notify_completion() noexcept override { core_.notify_completion(); }

    [[nodiscard]] auto frame_for(std::coroutine_handle<> handle) const -> AsyncFramePtr override { return core_.frame_for(handle); }

    void prepare_transfer(const AsyncFramePtr &frame) override {
        core_.clear_suspend_state(frame);
        AsyncScheduler::prepare_transfer(frame);
    }

    void begin_wait(std::coroutine_handle<> handle) noexcept override { core_.begin_wait(handle); }

    void post(std::coroutine_handle<> handle) override { core_.post(handle); }

    void post_frame(const AsyncFramePtr &frame) override { core_.post(frame); }

    [[nodiscard]] auto post_completion(AsyncCompletion &&completion) -> bool override {
        return core_.post_completion(std::move(completion));
    }

    [[nodiscard]] auto make_waiter(std::coroutine_handle<> handle) -> WaiterTokenPtr override {
        return core_.make_waiter(handle, control());
    }

    void schedule_timer(std::chrono::steady_clock::time_point deadline, const WaiterTokenPtr &token) override {
        core_.schedule_timer(deadline, token);
    }

    void cancel_waiters(std::coroutine_handle<> handle) noexcept override { core_.cancel_waiters(handle); }

    void block(std::coroutine_handle<> handle, std::string reason) override { core_.block(handle, std::move(reason)); }

    void attach_child(std::coroutine_handle<> child, std::coroutine_handle<> parent) override { core_.attach_child(child, parent); }

    void attach_child_frame(const AsyncFramePtr &child, std::coroutine_handle<> parent) override { core_.attach_child(child, parent); }

    [[nodiscard]] auto run(AsyncTask &task, std::string &blocked_reason, std::exception_ptr &escaped, bool wait_for_work)
        -> BlockingAsyncStatus {
        AsyncSchedulerScope scheduler_scope(this);
        task.set_scheduler(this);
        task.frame()->framework_context = ctx_;
        core_.register_frame(0, task.frame());
        core_.post(task.frame());

        // A canceled hook can repeatedly post itself without ever becoming idle.
        // Bound scheduler turns for that hook so later fixture releases still run.
        constexpr std::size_t max_cleanup_resumes = 1024;
        std::size_t           cleanup_resumes     = 0;
        while (true) {
            while (true) {
                core_.post_due_timers();
                auto ready = core_.pop_ready();
                auto frame = ready.frame;
                if (!ready || !frame->handle) {
                    break;
                }
                if (frame->is_canceled() || frame->done()) {
                    continue;
                }
                if (!wait_for_work && cleanup_resumes++ == max_cleanup_resumes) {
                    blocked_reason = "canceled fixture teardown exceeded its ready-work limit";
                    return BlockingAsyncStatus::Blocked;
                }

                try {
                    gentest::runner::detail::CurrentTestContextScope current_scope(ctx_);
                    core_.clear_suspend_state(frame);
                    (void)ready.resume();
                } catch (...) {
                    // A coroutine built without exceptions, or a foreign one, can let one escape.
                    escaped = std::current_exception();
                    // The callers' frames are destroyed later, when nothing unwinds.
                    gentest::runner::detail::CurrentTestContextScope current_scope(ctx_);
                    preserve_local_fixture_skip();
                    return BlockingAsyncStatus::Completed;
                }
            }

            core_.post_due_timers();
            if (core_.has_ready()) {
                continue;
            }

            if (!task.handle() || task.handle().done()) {
                cancel_all_waiters();
                return BlockingAsyncStatus::Completed;
            }

            // Cancellation runs ready cleanup work but cannot wait for an external producer.
            if (!wait_for_work) {
                break;
            }

            if ((!ctx_ || ctx_->adopted_contexts.load(std::memory_order_acquire) == 0) && !core_.has_work()) {
                break;
            }

            wait_for_ready_or_adopted_release();
            if (core_.has_ready()) {
                continue;
            }
        }

        if (!task.handle() || task.handle().done()) {
            cancel_all_waiters();
            return BlockingAsyncStatus::Completed;
        }

        const auto suspended = core_.suspended_state_for(0);
        blocked_reason       = suspended.sequence != 0 ? suspended.reason : "async task cannot resume";
        gentest::runner::append_held_exceptions(blocked_reason, core_.held_exceptions_for(0));
        cancel_all_waiters();
        return BlockingAsyncStatus::Blocked;
    }

  private:
    void wait_for_ready_or_adopted_release() {
        const auto no_pending_wait_locked = [&] {
            return (!ctx_ || ctx_->adopted_contexts.load(std::memory_order_acquire) == 0) && !core_.has_work();
        };
        const auto ready_or_done_waiting_locked = [&] { return core_.has_ready() || no_pending_wait_locked(); };

        std::unique_lock<std::mutex>                         wake_lk(adopted_release_wake_->mtx);
        const auto                                           wake_generation = adopted_release_wake_->generation;
        std::optional<std::chrono::steady_clock::time_point> wake_deadline;
        if (ready_or_done_waiting_locked()) {
            return;
        }
        wake_deadline            = core_.next_timer_deadline();
        const auto wake_observed = [&] { return adopted_release_wake_->generation != wake_generation; };
        if (wake_deadline) {
            (void)adopted_release_wake_->cv.wait_until(wake_lk, *wake_deadline, wake_observed);
        } else {
            adopted_release_wake_->cv.wait(wake_lk, wake_observed);
        }
    }

    void cancel_all_waiters() {
        gentest::runner::detail::CurrentTestContextScope scope(ctx_);
        core_.cancel_all();
    }

    std::shared_ptr<TestContextInfo>                     ctx_;
    std::shared_ptr<TestContextInfo::AdoptedReleaseWake> adopted_release_wake_;
    gentest::runner::AsyncSchedulerCore                  core_;
};

// The caller gets one error text: every recorded failure in order, then what
// ended the task. A failed assertion is already recorded, so it is no cause.
auto report_failures(TestContextInfo &ctx, TestContextInfo *parent, std::string_view cause) -> std::string {
    std::vector<std::string> failures;
    {
        std::lock_guard lock(ctx.mtx);
        failures = ctx.failures;
    }

    if (parent && !failures.empty()) {
        std::lock_guard lock(parent->mtx);
        parent->hook_failures.insert(parent->hook_failures.end(), failures.begin(), failures.end());
        parent->hook_cause = cause;
    }

    if (!cause.empty()) {
        failures.emplace_back(cause);
    }
    return fmt::to_string(fmt::join(failures, "; "));
}

// An abandoned frame and the objects its locals own are never released. Keeping
// its address reachable stops leak checkers from reporting that known limitation.
void keep_reachable(void *coroutine) {
    static auto &mutex      = *new std::mutex;
    static auto &coroutines = *new std::vector<void *>;

    std::lock_guard lock(mutex);
    coroutines.push_back(coroutine);
}

auto runtime_skip_reason_or_default(const std::shared_ptr<TestContextInfo> &ctx) -> std::string {
    if (!ctx) {
        return "skip requested";
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    if (!ctx->runtime_skip_reason.empty()) {
        return ctx->runtime_skip_reason;
    }
    return "skip requested";
}

} // namespace

auto current_async_scheduler() noexcept -> AsyncScheduler * { return g_current_async_scheduler; }

auto current_async_frame() noexcept -> AsyncFrame * { return g_current_async_frame; }

auto set_current_async_frame(AsyncFrame *frame) noexcept -> AsyncFrame * { return std::exchange(g_current_async_frame, frame); }

auto current_async_frame_scope() noexcept -> AsyncFrameScope * { return g_current_async_frame_scope; }

auto set_current_async_frame_scope(AsyncFrameScope *scope) noexcept -> AsyncFrameScope * {
    return std::exchange(g_current_async_frame_scope, scope);
}

void resume_async_frame(AsyncFrame &frame) {
    try {
        frame.resume_claimed();
    } catch (...) {
        // Native calls and returns switch coroutines without returning here, so
        // the frame that ran last may be a child or the parent of the resumed one.
        // If it catches its own exceptions, a foreign coroutine that it awaits threw,
        // and it can be destroyed where it is suspended. Otherwise it may have thrown
        // itself, or own a foreign coroutine whose suspension point is stale.
        if (auto *last = current_async_frame(); !last->catches_exceptions()) {
            last->abandon();
            keep_reachable(last->address());
        }
        throw;
    }
}

auto set_current_async_scheduler(AsyncScheduler *scheduler) noexcept -> AsyncScheduler * {
    auto *previous            = g_current_async_scheduler;
    g_current_async_scheduler = scheduler;
    return previous;
}

static auto run_async_task(gentest::awaitable<void> operation, std::string_view label, std::string &error_out, bool wait_for_work) -> bool {
    error_out.clear();
    const auto parent = current_test();
    auto       ctx    = gentest::runner::detail::make_active_test_context(label);
    // Keep the configured log mode. A live parent may suppress stdout for
    // its renderer, but this nested context has no renderer of its own.
    if (parent)
        ctx->recording = parent->recording;

    AsyncTaskPtr task_ptr;
    {
        gentest::runner::detail::CurrentTestContextScope current_scope(ctx);
        task_ptr = make_async_task(std::move(operation));
    }

    std::string        blocked_reason;
    std::exception_ptr exception;
    auto               status = BlockingAsyncStatus::Blocked;
    {
        BlockingAsyncScheduler scheduler(ctx);
        status = task_ptr ? scheduler.run(*task_ptr, blocked_reason, exception, wait_for_work) : BlockingAsyncStatus::Blocked;
    }
    if (!exception && task_ptr) {
        exception = task_ptr->exception();
    }

    if (status != BlockingAsyncStatus::Completed) {
        admit_first_guards(*ctx);
    }
    gentest::runner::detail::request_active_test_context_stop(ctx);
    gentest::runner::detail::retire_async_task(ctx, task_ptr);

    // The owning phase decides whether to print captured hook logs. All
    // nested workers have drained, but the parent may still have workers.
    if (parent && !ctx->logs.empty()) {
        std::lock_guard lock(parent->mtx);
        append_moved(parent->logs, ctx->logs);
        parent->log_count += ctx->log_count;
    }

    close_context_to_late_operations(*ctx);
    flush_current_buffer_for(ctx.get());

    // Canceled fixture teardown runs in a nested context. Only the owning
    // case knows whether to retain directories after all hooks finish.
    if (const auto owner = current_test(); owner && !ctx->temporary_directories.empty()) {
        append_moved(owner->temporary_directories, ctx->temporary_directories);
        ctx->temporary_directories.clear();
    }

    if (status != BlockingAsyncStatus::Completed) {
        error_out = report_failures(*ctx, parent.get(), blocked_reason.empty() ? "async task cannot resume" : blocked_reason);
        return false;
    }

    // A skip explains the outcome only if no check failed first, and a failed
    // assertion is normally recorded already.
    std::string cause;
    std::string fallback;
    if (exception) {
        try {
            std::rethrow_exception(exception);
        } catch (const blocked_exception &e) { cause = e.reason(); } catch (const skip_exception &) {
            fallback = runtime_skip_reason_or_default(ctx);
        } catch (const gentest::assertion &e) { fallback = e.message(); } catch (const std::exception &e) {
            cause = fmt::format("std::exception: {}", e.what());
        } catch (...) { cause = "unknown exception"; }
    }

    error_out = report_failures(*ctx, parent.get(), cause);
    if (error_out.empty()) {
        error_out = std::move(fallback);
    }
    return error_out.empty();
}

auto run_async_task_blocking(awaitable<void> task, std::string_view label, std::string &error_out) -> bool {
    return run_async_task(std::move(task), label, error_out, true);
}

auto run_canceled_fixture_teardown(awaitable<void> task, std::string &error_out) -> bool {
    return run_async_task(std::move(task), "async local fixture teardown", error_out, false);
}

} // namespace gentest::detail
