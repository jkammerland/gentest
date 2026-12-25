#include "runner_async_scheduler.h"

#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/runtime_context.h"
#include "runner_context_scope.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <exception>
#include <filesystem>
#include <fmt/format.h>
#include <iterator>
#include <ranges>
#include <string_view>
#include <utility>

namespace gentest::runner {
namespace {

constexpr std::string_view kAsyncCannotResumeMessage = "cannot resume async test";

void finish_manual_body(AsyncCaseRun &run) {
    if (run.manual_body == ManualBodyState::Active) {
        gentest::detail::notify_case_body_finish();
        run.manual_body = ManualBodyState::Inactive;
    }
}

auto suspend_location_text(std::string_view file, unsigned line) -> std::string {
    if (file.empty() || line == 0) {
        return {};
    }
    std::filesystem::path p{std::string(file)};
    p                     = p.lexically_normal();
    std::string s         = p.generic_string();
    auto        keep_from = [&](std::string_view marker) -> bool {
        const std::size_t pos = s.find(marker);
        if (pos != std::string::npos) {
            s = s.substr(pos);
            return true;
        }
        return false;
    };
    (void)(keep_from("tests/") || keep_from("include/") || keep_from("src/") || keep_from("tools/"));
    return fmt::format("{}:{}", s, line);
}

} // namespace

BatchAsyncScheduler::BatchAsyncScheduler(std::vector<AsyncCaseRun> &runs, AsyncStatusRenderer *renderer)
    : runs_(runs), renderer_(renderer), adopted_release_wake_(std::make_shared<gentest::detail::TestContextInfo::AdoptedReleaseWake>()),
      core_([this] { adopted_release_wake_->notify_one(); }) {
    adopted_release_wake_->track_contexts = true;
}

BatchAsyncScheduler::~BatchAsyncScheduler() {
    deactivate();
    for (std::size_t owner = 0; owner < runs_.size(); ++owner) {
        cancel_owner(owner);
    }
}

void BatchAsyncScheduler::notify_completion() noexcept { core_.notify_completion(); }

auto BatchAsyncScheduler::frame_for(std::coroutine_handle<> handle) const -> gentest::detail::AsyncFramePtr {
    return core_.frame_for(handle);
}

void BatchAsyncScheduler::prepare_transfer(const gentest::detail::AsyncFramePtr &frame) {
    core_.clear_suspend_state(frame);
    gentest::detail::AsyncScheduler::prepare_transfer(frame);
}

void BatchAsyncScheduler::begin_wait(std::coroutine_handle<> handle) noexcept { core_.begin_wait(handle); }

void BatchAsyncScheduler::post(std::coroutine_handle<> handle) { core_.post(handle); }

void BatchAsyncScheduler::post_frame(const gentest::detail::AsyncFramePtr &frame) { core_.post(frame); }

auto BatchAsyncScheduler::post_completion(gentest::detail::AsyncCompletion &&completion) -> bool {
    return core_.post_completion(std::move(completion));
}

void BatchAsyncScheduler::block(std::coroutine_handle<> handle, std::string reason) { core_.block(handle, std::move(reason)); }

void BatchAsyncScheduler::block_at(std::coroutine_handle<> handle, std::string reason, const std::source_location &loc) {
    core_.block(handle, std::move(reason), loc);
}

void BatchAsyncScheduler::yield_at(std::coroutine_handle<> handle, const std::source_location &loc) { core_.yield(handle, loc); }

void BatchAsyncScheduler::attach_child(std::coroutine_handle<> child, std::coroutine_handle<> parent) { core_.attach_child(child, parent); }

void BatchAsyncScheduler::attach_child_frame(const gentest::detail::AsyncFramePtr &child, std::coroutine_handle<> parent) {
    core_.attach_child(child, parent);
}

auto BatchAsyncScheduler::make_waiter(std::coroutine_handle<> handle) -> WaiterTokenPtr { return core_.make_waiter(handle, control()); }

void BatchAsyncScheduler::schedule_timer(std::chrono::steady_clock::time_point deadline, const WaiterTokenPtr &token) {
    core_.schedule_timer(deadline, token);
}

void BatchAsyncScheduler::cancel_waiters(std::coroutine_handle<> handle) noexcept { core_.cancel_waiters(handle); }

void BatchAsyncScheduler::add_top_level(std::size_t run_index, gentest::detail::AsyncTask &task) {
    active_.insert(run_index);
    register_adopted_release_wake_for(run_index);
    task.set_scheduler(this);
    task.frame()->framework_context = runs_[run_index].ctxinfo;
    core_.register_frame(run_index, task.frame());
    core_.post(task.frame());
}

auto BatchAsyncScheduler::run_one_ready() -> bool {
    gentest::detail::AsyncSchedulerScope scheduler_scope(this);
    core_.post_due_timers();
    return resume_one_ready();
}

void BatchAsyncScheduler::run_ready() { (void)run_ready(ProgressCallback{}); }

auto BatchAsyncScheduler::run_ready(const ProgressCallback &after_progress) -> bool {
    gentest::detail::AsyncSchedulerScope scheduler_scope(this);
    core_.post_due_timers();
    for (std::size_t remaining = core_.ready_size(); remaining != 0; --remaining) {
        core_.post_due_timers();
        if (!resume_one_ready()) {
            return false;
        }
        if (after_progress && after_progress()) {
            return true;
        }
    }
    return false;
}

auto BatchAsyncScheduler::has_ready() const noexcept -> bool { return core_.has_ready(); }

void BatchAsyncScheduler::cancel_owner(std::size_t owner) {
    if (owner < runs_.size()) {
        gentest::runner::detail::CurrentTestContextScope scope(runs_[owner].ctxinfo);
        // The task will never resume. Frame destruction and cancellation callbacks are teardown.
        finish_manual_body(runs_[owner]);
        core_.cancel_owner(owner);
        active_.erase(owner);
    }
}

auto BatchAsyncScheduler::finish_unresumable(const StopCallback &should_stop, const ProgressCallback &after_progress) -> bool {
    do {
        if (drain_ready_and_adopted_work(should_stop, after_progress) || fail_unresumable(should_stop, after_progress)) {
            return true;
        }
    } while (core_.has_ready());
    return false;
}

auto BatchAsyncScheduler::fail_unresumable(const StopCallback &should_stop, const ProgressCallback &after_progress) -> bool {
    // Completing a suspended run can mutate the active set during this pass.
    const std::vector<std::size_t> remaining(active_.begin(), active_.end());
    for (const auto i : remaining) {
        if (after_progress && after_progress()) {
            return true;
        }
        if (should_stop && should_stop()) {
            return true;
        }
        auto &run = runs_[i];
        if (run.finalized || !run.task || !run.task->handle() || run.task->handle().done() || run.exception != InvokeException::None) {
            continue;
        }
        run.exception        = InvokeException::Failure;
        const auto suspended = core_.suspended_state_for(i);
        run.message          = format_cannot_resume_message(suspended);
        append_held_exceptions(run.message, core_.held_exceptions_for(i));
        {
            gentest::runner::detail::CurrentTestContextScope current_scope(run.ctxinfo);
            finish_manual_body(run);
            if (!suspended.file.empty() && suspended.line != 0) {
                gentest::detail::record_failure_at(run.message, suspended.file, suspended.line);
            } else {
                gentest::detail::record_failure(run.message);
            }
        }
        complete(i);
        gentest::runner::detail::run_cancel_hooks_for_workers(run.ctxinfo);
        if (after_progress && after_progress()) {
            return true;
        }
        if (should_stop && should_stop()) {
            return true;
        }
        if (core_.has_ready()) {
            return false;
        }
    }
    return false;
}

void BatchAsyncScheduler::run() { (void)finish_unresumable(); }

auto BatchAsyncScheduler::owner_for(std::coroutine_handle<> handle) const -> std::size_t { return core_.owner_for(handle); }

void BatchAsyncScheduler::register_adopted_release_wake_for(std::size_t run_index) {
    if (run_index >= runs_.size() || !runs_[run_index].ctxinfo) {
        return;
    }
    auto *ctx = runs_[run_index].ctxinfo.get();
    if (!context_owners_.emplace(ctx, run_index).second) {
        return;
    }
    gentest::detail::register_adopted_release_wake(runs_[run_index].ctxinfo, adopted_release_wake_);
}

auto BatchAsyncScheduler::format_cannot_resume_message(const AsyncSchedulerCore::SuspendedState &state) const -> std::string {
    std::string message(kAsyncCannotResumeMessage);
    const auto  location = suspend_location_text(state.file, state.line);
    if (!location.empty()) {
        fmt::format_to(std::back_inserter(message), "; suspended at {}", location);
    }
    if (state.sequence != 0 && !state.reason.empty()) {
        fmt::format_to(std::back_inserter(message), ": {}", state.reason);
    }
    return message;
}

bool BatchAsyncScheduler::run_is_complete(std::size_t owner) const {
    if (owner >= runs_.size()) {
        return false;
    }
    const auto &run = runs_[owner];
    return run.exception != InvokeException::None || !run.task || !run.task->handle() || run.task->handle().done();
}

void BatchAsyncScheduler::complete(std::size_t owner) {
    if (owner >= runs_.size() || runs_[owner].finalized || runs_[owner].ready_to_finalize) {
        return;
    }
    cancel_owner(owner);
    if (runs_[owner].ctxinfo) {
        const auto &task = runs_[owner].task;
        if (task && task->handle() && !task->handle().done()) {
            gentest::detail::admit_first_guards(*runs_[owner].ctxinfo);
        }
        gentest::runner::detail::request_active_test_context_stop(runs_[owner].ctxinfo);
    }
    runs_[owner].ready_to_finalize = true;
    completed_.push_back(owner);
    if (runs_[owner].ctxinfo && runs_[owner].ctxinfo->adopted_contexts.load(std::memory_order_acquire) != 0) {
        active_.insert(owner);
    }
    adopted_release_wake_->notify_one();
}

void BatchAsyncScheduler::collect_worker_progress() {
    // Worker notifications share the wait mutex. A lease can be released at any point
    // between completion and the executor deciding to defer the result.
    std::lock_guard lock(adopted_release_wake_->mtx);
    for (const auto *ctx : adopted_release_wake_->changed_contexts) {
        const auto  owner = context_owners_.at(ctx);
        const auto &run   = runs_[owner];
        if (!run.ready_to_finalize || !active_.contains(owner)) {
            continue;
        }
        if (!run.finalized) {
            completed_.push_back(owner);
        }
        if (ctx->adopted_contexts.load(std::memory_order_acquire) == 0) {
            active_.erase(owner);
        }
    }
    adopted_release_wake_->changed_contexts.clear();
}

void BatchAsyncScheduler::take_completed(std::vector<std::size_t> &owners) {
    collect_worker_progress();
    owners.clear();
    owners.swap(completed_);

    // Finalize a ready pass in registration order, including owners woken by workers.
    if (owners.size() > 1) {
        std::ranges::sort(owners);
        const auto duplicates = std::ranges::unique(owners);
        owners.erase(duplicates.begin(), duplicates.end());
    }
}

auto BatchAsyncScheduler::resume_one_ready() -> bool {
    while (auto ready = core_.pop_ready()) {
        auto frame = ready.frame;
        if (!frame || !frame->handle) {
            continue;
        }
        const auto owner = core_.owner_for(frame);
        if (owner >= runs_.size()) {
            continue;
        }
        if (frame->is_canceled() || frame->done()) {
            continue;
        }
        auto &run = runs_[owner];
        if (run.finalized) {
            continue;
        }
        {
            gentest::runner::detail::CurrentTestContextScope current_scope(run.ctxinfo);
            if (renderer_) {
                renderer_->mark_running(owner);
            }
            core_.clear_suspend_state(frame);
            std::exception_ptr escaped;
            try {
                if (run.manual_body == ManualBodyState::Pending) {
                    gentest::detail::notify_case_body_start();
                    run.manual_body = ManualBodyState::Active;
                }
                (void)ready.resume();
            } catch (...) {
                // A coroutine built without exceptions, or a foreign one, can let one escape.
                escaped = std::current_exception();
            }
            classify_async_exception(run, escaped);
        }

        if (run_is_complete(owner)) {
            complete(owner);
        } else if (renderer_ && run.exception == InvokeException::None) {
            const auto suspended = core_.suspended_state_for(owner);
            if (suspended.kind == AsyncSchedulerCore::SuspendKind::Yielded) {
                renderer_->mark_yielded(owner, suspended.reason, suspended.file, suspended.line);
            } else {
                renderer_->mark_suspended(owner, suspended.reason, suspended.file, suspended.line);
            }
        }
        return true;
    }
    return false;
}

auto BatchAsyncScheduler::has_unfinished_adopted_work() const -> bool {
    return std::ranges::any_of(active_, [&](std::size_t owner) {
        const auto &run = runs_[owner];
        if (run.finalized || !run.ctxinfo || run.ctxinfo->adopted_contexts.load(std::memory_order_acquire) == 0) {
            return false;
        }
        if (run.ready_to_finalize) {
            return true;
        }
        return run.task && run.task->handle() && !run.task->handle().done() && run.exception == InvokeException::None;
    });
}

void BatchAsyncScheduler::wait_for_ready_or_adopted_release(const StopCallback &should_stop) {
    const auto stop_or_progress_locked = [&] {
        // A release between the last progress callback and taking the wait lock must not be lost.
        return !adopted_release_wake_->changed_contexts.empty() || core_.has_ready() ||
               (!has_unfinished_adopted_work() && !core_.has_work()) || (should_stop && should_stop());
    };

    while (true) {
        std::unique_lock<std::mutex>                         wake_lk(adopted_release_wake_->mtx);
        const auto                                           wake_generation = adopted_release_wake_->generation;
        std::optional<std::chrono::steady_clock::time_point> wake_deadline;
        if (stop_or_progress_locked()) {
            break;
        }
        wake_deadline = core_.next_timer_deadline();
        if (renderer_) {
            if (const auto renderer_deadline = renderer_->next_refresh_deadline();
                renderer_deadline && (!wake_deadline || *renderer_deadline < *wake_deadline)) {
                wake_deadline = renderer_deadline;
            }
        }
        const auto wake_observed = [&] { return adopted_release_wake_->generation != wake_generation; };
        if (wake_deadline) {
            (void)adopted_release_wake_->cv.wait_until(wake_lk, *wake_deadline, wake_observed);
        } else {
            adopted_release_wake_->cv.wait(wake_lk, wake_observed);
        }
        break;
    }
    if (renderer_) {
        renderer_->refresh_if_due();
    }
    core_.post_due_timers();
}

auto BatchAsyncScheduler::drain_ready_and_adopted_work(const StopCallback &should_stop, const ProgressCallback &after_progress) -> bool {
    do {
        core_.post_due_timers();
        while (has_ready()) {
            if (should_stop && should_stop()) {
                return true;
            }
            if (!run_one_ready()) {
                break;
            }
            if (after_progress && after_progress()) {
                return true;
            }
            if (should_stop && should_stop()) {
                return true;
            }
        }
        collect_worker_progress();
        if (after_progress && after_progress()) {
            return true;
        }
        if (should_stop && should_stop()) {
            return true;
        }
        if (!has_unfinished_adopted_work() && !core_.has_work()) {
            return false;
        }
        wait_for_ready_or_adopted_release(should_stop);
    } while (true);
}

} // namespace gentest::runner
