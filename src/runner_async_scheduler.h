#pragma once

#include "async_scheduler_core.h"
#include "gentest/detail/runtime_context.h"
#include "runner_async_state.h"
#include "runner_async_status_renderer.h"

#include <chrono>
#include <coroutine>
#include <cstddef>
#include <functional>
#include <memory>
#include <set>
#include <source_location>
#include <string>
#include <unordered_map>
#include <vector>

namespace gentest::runner {

class BatchAsyncScheduler final : public gentest::detail::AsyncScheduler {
  public:
    using StopCallback     = std::function<bool()>;
    using ProgressCallback = std::function<bool()>;

    BatchAsyncScheduler(std::vector<AsyncCaseRun> &runs, AsyncStatusRenderer *renderer);
    ~BatchAsyncScheduler() override;

    void               notify_completion() noexcept override;
    [[nodiscard]] auto frame_for(std::coroutine_handle<> handle) const -> gentest::detail::AsyncFramePtr override;
    void               prepare_transfer(const gentest::detail::AsyncFramePtr &frame) override;
    void               begin_wait(std::coroutine_handle<> handle) noexcept override;
    void               post(std::coroutine_handle<> handle) override;
    void               post_frame(const gentest::detail::AsyncFramePtr &frame) override;
    [[nodiscard]] auto post_completion(gentest::detail::AsyncCompletion &&completion) -> bool override;
    void               block(std::coroutine_handle<> handle, std::string reason) override;
    void               block_at(std::coroutine_handle<> handle, std::string reason, const std::source_location &loc) override;
    void               yield_at(std::coroutine_handle<> handle, const std::source_location &loc) override;
    void               attach_child(std::coroutine_handle<> child, std::coroutine_handle<> parent) override;
    void               attach_child_frame(const gentest::detail::AsyncFramePtr &child, std::coroutine_handle<> parent) override;
    [[nodiscard]] auto make_waiter(std::coroutine_handle<> handle) -> WaiterTokenPtr override;
    void               schedule_timer(std::chrono::steady_clock::time_point deadline, const WaiterTokenPtr &token) override;
    void               cancel_waiters(std::coroutine_handle<> handle) noexcept override;

    void               add_top_level(std::size_t run_index, gentest::detail::AsyncTask &task);
    [[nodiscard]] auto run_one_ready() -> bool;
    void               run_ready();
    // Resumes at most the entries ready at entry, so re-queued yields wait for the
    // next pass. Returns true as soon as after_progress requests a stop.
    [[nodiscard]] auto run_ready(const ProgressCallback &after_progress) -> bool;
    [[nodiscard]] auto has_ready() const noexcept -> bool;
    void               cancel_owner(std::size_t owner);
    // Destroying a failed case can complete another case's wait. Those cases run
    // before the next one is given up.
    [[nodiscard]] auto finish_unresumable(const StopCallback &should_stop = {}, const ProgressCallback &after_progress = {}) -> bool;
    void               run();

    // Consume this pass's newly completed owners and any waiting owners whose workers made progress.
    void take_completed(std::vector<std::size_t> &owners);

  private:
    [[nodiscard]] auto owner_for(std::coroutine_handle<> handle) const -> std::size_t;
    void               register_adopted_release_wake_for(std::size_t run_index);
    [[nodiscard]] auto format_cannot_resume_message(const AsyncSchedulerCore::SuspendedState &state) const -> std::string;
    [[nodiscard]] bool run_is_complete(std::size_t owner) const;
    void               complete(std::size_t owner);
    void               collect_worker_progress();
    [[nodiscard]] auto resume_one_ready() -> bool;
    [[nodiscard]] auto has_unfinished_adopted_work() const -> bool;
    void               wait_for_ready_or_adopted_release(const StopCallback &should_stop);
    [[nodiscard]] auto drain_ready_and_adopted_work(const StopCallback &should_stop, const ProgressCallback &after_progress) -> bool;
    [[nodiscard]] auto fail_unresumable(const StopCallback &should_stop, const ProgressCallback &after_progress) -> bool;

    std::vector<AsyncCaseRun>                                                &runs_;
    AsyncStatusRenderer                                                      *renderer_ = nullptr;
    std::shared_ptr<gentest::detail::TestContextInfo::AdoptedReleaseWake>     adopted_release_wake_;
    std::unordered_map<const gentest::detail::TestContextInfo *, std::size_t> context_owners_;
    std::set<std::size_t>                                                     active_;
    std::vector<std::size_t>                                                  completed_;
    AsyncSchedulerCore                                                        core_;
};

} // namespace gentest::runner
