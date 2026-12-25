#pragma once

#include "async_timer_queue.h"
#include "gentest/async.h"
#include "gentest/detail/runtime_context.h"

#include <algorithm>
#include <chrono>
#include <coroutine>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <exception>
#include <functional>
#include <limits>
#include <mutex>
#include <optional>
#include <ranges>
#include <source_location>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace gentest::runner {

class AsyncSchedulerCore {
  public:
    enum class SuspendKind { Suspended, Yielded };

    struct SuspendedState {
        SuspendKind   kind = SuspendKind::Suspended;
        std::string   reason;
        std::string   file;
        unsigned      line     = 0;
        std::uint64_t sequence = 0;
    };

    using FramePtr       = gentest::detail::AsyncFramePtr;
    using WaiterTokenPtr = gentest::detail::AsyncScheduler::WaiterTokenPtr;
    using WakeCallback   = std::function<void()>;
    using Clock          = gentest::detail::AsyncTimePoint (*)() noexcept;
    using Completion     = gentest::detail::AsyncCompletion;
    using ReadyEntry     = gentest::detail::AsyncReadyEntry;

    static constexpr std::size_t kInvalidOwner = std::numeric_limits<std::size_t>::max();

    explicit AsyncSchedulerCore(WakeCallback wake = {}, Clock now = &std::chrono::steady_clock::now) : wake_(std::move(wake)), now_(now) {}

    void set_wake_callback(WakeCallback wake) { wake_ = std::move(wake); }
    void notify_completion() { notify_wake(true); }

    [[nodiscard]] auto frame_for(std::coroutine_handle<> handle) const -> FramePtr {
        std::lock_guard<std::mutex> lock(mtx_);
        return frame_for_locked(handle.address());
    }

    void register_frame(std::size_t owner, const FramePtr &frame) {
        if (!frame || !frame->handle) {
            return;
        }
        std::lock_guard<std::mutex> lk(mtx_);
        frames_[frame->address()] = frame;
        owners_[frame->address()] = owner;
    }

    [[nodiscard]] auto owner_for(std::coroutine_handle<> handle) const -> std::size_t {
        std::lock_guard<std::mutex> lk(mtx_);
        return owner_for_locked(handle.address());
    }

    [[nodiscard]] auto owner_for(const FramePtr &frame) const -> std::size_t {
        if (!frame) {
            return kInvalidOwner;
        }
        std::lock_guard<std::mutex> lk(mtx_);
        return owner_for_locked(frame->address());
    }

    [[nodiscard]] auto make_waiter(std::coroutine_handle<> handle, const std::shared_ptr<gentest::detail::AsyncScheduler::Control> &control)
        -> WaiterTokenPtr {
        FramePtr frame;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            frame = frame_for_locked(handle.address());
        }

        auto token = std::make_shared<gentest::detail::AsyncScheduler::WaiterToken>(control, frame);
        if (!frame || frame->is_canceled()) {
            token->cancel();
            return token;
        }

        std::lock_guard<std::mutex> lk(mtx_);
        if (owner_for_locked(frame->address()) == kInvalidOwner) {
            token->cancel();
            return token;
        }
        auto &tokens = waiter_tokens_[frame->address()];
        prune_expired_waiter_tokens(tokens);
        tokens.push_back(token);
        return token;
    }

    void begin_wait(std::coroutine_handle<> handle) noexcept {
        FramePtr frame;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            frame = frame_for_locked(handle.address());
            blocked_.erase(handle.address());
        }
        if (frame) {
            frame->begin_wait();
        }
    }

    void post(std::coroutine_handle<> handle) {
        FramePtr frame;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            frame = frame_for_locked(handle.address());
        }
        post(frame);
    }

    void post(const FramePtr &frame) {
        if (!frame || frame->is_canceled() || frame->done()) {
            return;
        }
        (void)post_completion(Completion{.frame = frame, .suspension = frame->suspension(), .address = frame->address()});
    }

    // The producer may only inspect admission metadata, never the coroutine.
    [[nodiscard]] auto post_completion(Completion &&completion) -> bool {
        {
            std::lock_guard<std::mutex> lock(mtx_);
            // A queued value can still be withdrawn. Keep its timeout competitor
            // eligible; FIFO delivery and the frame claim select one outcome.
            if (!completion.active() || (completion.reason != gentest::detail::AsyncResumeReason::Timeout &&
                                         completion.suspension->admitted.load(std::memory_order_acquire))) {
                return false;
            }
            completion.admitted_at = now_();
            ready_.push_back(std::move(completion));
            ready_.back().suspension->admitted.store(true, std::memory_order_release);
        }
        notify_wake(true);
        return true;
    }

    void block(std::coroutine_handle<> handle, std::string reason, const std::source_location &loc = {}) {
        block(handle, SuspendKind::Suspended, std::move(reason), loc);
    }

    void block(std::coroutine_handle<> handle, SuspendKind kind, std::string reason, const std::source_location &loc = {}) {
        if (!handle) {
            return;
        }
        std::lock_guard<std::mutex> lk(mtx_);
        const auto                  owner = owner_for_locked(handle.address());
        if (owner == kInvalidOwner) {
            return;
        }
        blocked_[handle.address()] = BlockedHandle{.owner    = owner,
                                                   .kind     = kind,
                                                   .sequence = ++suspend_sequence_,
                                                   .reason   = reason.empty() ? std::string("async test cannot resume") : std::move(reason),
                                                   .file     = loc.file_name() == nullptr ? std::string{} : std::string(loc.file_name()),
                                                   .line     = loc.line()};
    }

    void yield(std::coroutine_handle<> handle, const std::source_location &loc) {
        if (!handle) {
            return;
        }

        bool should_wake = false;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            auto                        frame = frame_for_locked(handle.address());
            const auto                  owner = owner_for_locked(handle.address());
            if (!frame || owner == kInvalidOwner || frame->is_canceled() || frame->done()) {
                return;
            }
            blocked_[handle.address()] = BlockedHandle{.owner    = owner,
                                                       .kind     = SuspendKind::Yielded,
                                                       .sequence = ++suspend_sequence_,
                                                       .reason   = "yielded cooperatively",
                                                       .file = loc.file_name() == nullptr ? std::string{} : std::string(loc.file_name()),
                                                       .line = loc.line()};
            auto registration          = frame->suspension();
            if (registration->active.load(std::memory_order_acquire) && !registration->admitted.load(std::memory_order_acquire)) {
                ready_.push_back(
                    Completion{.frame = frame, .suspension = registration, .address = frame->address(), .admitted_at = now_()});
                registration->admitted.store(true, std::memory_order_release);
            }
            should_wake = true;
        }
        notify_wake(should_wake);
    }

    void attach_child(const FramePtr &child, std::coroutine_handle<> parent) {
        if (!child || !child->handle || !parent) {
            return;
        }
        if (auto parent_frame = frame_for(parent)) {
            child->inherit_stop_token(parent_frame->stop_token());
            child->framework_context = parent_frame->framework_context;
            if (!child->diagnostic_context)
                child->diagnostic_context = gentest::detail::clone_diagnostic_context(parent_frame->diagnostic_context);
        }
        std::lock_guard<std::mutex> lk(mtx_);
        const auto                  parent_owner = owner_for_locked(parent.address());
        if (parent_owner == kInvalidOwner) {
            return;
        }
        frames_[child->address()] = child;
        owners_[child->address()] = parent_owner;
        auto &children            = children_[parent.address()];
        auto &parents             = parents_[child->address()];
        children.push_back(ChildReference{
            .child             = child->address(),
            .parent_link_index = parents.size(),
        });
        parents.push_back(ParentReference{
            .parent      = parent.address(),
            .child_index = children.size() - 1,
        });
    }

    // NOLINTNEXTLINE(bugprone-easily-swappable-parameters) - Mirrors the public scheduler hook.
    void attach_child(std::coroutine_handle<> child, std::coroutine_handle<> parent) {
        if (!child) {
            return;
        }
        FramePtr child_frame;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            child_frame = frame_for_locked(child.address());
        }
        attach_child(child_frame, parent);
    }

    void schedule_timer(std::chrono::steady_clock::time_point deadline, const WaiterTokenPtr &token) {
        if (!token) {
            return;
        }
        std::vector<WaiterTokenPtr> retired;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            retired = timers_.push(deadline, token);
        }
        notify_wake(true);
    }

    // Timer entries held by the queue, including stale ones awaiting compaction.
    [[nodiscard]] auto timer_entries() const -> std::size_t {
        std::lock_guard<std::mutex> lk(mtx_);
        return timers_.size();
    }

    void post_due_timers() {
        std::vector<WaiterTokenPtr> due;
        {
            std::lock_guard<std::mutex> lk(mtx_);
            due = timers_.pop_due(now_());
        }
        for (auto &token : due) {
            token->post();
        }
    }

    [[nodiscard]] auto next_timer_deadline() -> std::optional<std::chrono::steady_clock::time_point> {
        std::lock_guard<std::mutex> lk(mtx_);
        return timers_.next_deadline();
    }

    // Admission moves work from an external capability into ready_. Observe
    // both sides under the same lock before declaring a task unresumable.
    [[nodiscard]] auto has_work() -> bool {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!ready_.empty() || timers_.has_pending()) {
            return true;
        }
        for (const auto &[address, tokens] : waiter_tokens_) {
            (void)address;
            for (const auto &weak : tokens) {
                if (auto token = weak.lock(); token && token->external() && token->active()) {
                    return true;
                }
            }
        }
        return false;
    }

    // Waiter-token entries tracked for a frame, including expired entries
    // that have not been pruned yet. Exposed for regression tests.
    [[nodiscard]] auto tracked_waiter_tokens(std::coroutine_handle<> handle) const -> std::size_t {
        std::lock_guard<std::mutex> lk(mtx_);
        const auto                  it = waiter_tokens_.find(handle.address());
        return it == waiter_tokens_.end() ? 0 : it->second.size();
    }

    [[nodiscard]] auto ready_size() const -> std::size_t {
        std::lock_guard<std::mutex> lk(mtx_);
        return ready_.size();
    }

    [[nodiscard]] auto has_ready() const -> bool {
        std::lock_guard<std::mutex> lk(mtx_);
        return !ready_.empty();
    }

    [[nodiscard]] auto pop_ready() -> ReadyEntry {
        while (true) {
            Completion completion;
            {
                std::lock_guard<std::mutex> lock(mtx_);
                if (ready_.empty()) {
                    return {};
                }
                completion = std::move(ready_.front());
                ready_.pop_front();
            }
            // Only the runner locks the weak frame and checks its generation.
            auto frame = completion.frame.lock();
            if (completion.active() && frame && frame->matches(completion.suspension)) {
                return ReadyEntry{.frame = std::move(frame), .completion = std::move(completion)};
            }
        }
    }

    void clear_suspend_state(const FramePtr &frame) {
        if (!frame) {
            return;
        }
        std::lock_guard<std::mutex> lk(mtx_);
        blocked_.erase(frame->address());
    }

    void cancel_owner(std::size_t owner) {
        cancel_matching([&](std::size_t frame_owner) { return frame_owner == owner; });
    }

    void cancel_waiters(std::coroutine_handle<> handle) {
        if (!handle) {
            return;
        }
        cancel_address(handle.address());
    }

    void cancel_all() {
        cancel_matching([](std::size_t) { return true; });
    }

    [[nodiscard]] auto suspended_state_for(std::size_t owner) const -> SuspendedState {
        SuspendedState              result{.reason = "waiting to resume"};
        std::lock_guard<std::mutex> lk(mtx_);
        for (const auto &[_, blocked] : blocked_) {
            if (blocked.owner == owner && !blocked.reason.empty() && blocked.sequence >= result.sequence) {
                result = SuspendedState{
                    .kind     = blocked.kind,
                    .reason   = blocked.reason,
                    .file     = blocked.file,
                    .line     = blocked.line,
                    .sequence = blocked.sequence,
                };
            }
        }
        return result;
    }

    // Exceptions waiting for a join that can no longer finish, outermost join first.
    [[nodiscard]] auto held_exceptions_for(std::size_t owner) const -> std::vector<std::exception_ptr> {
        std::vector<std::exception_ptr> held;
        std::vector<void *>             pending;
        std::lock_guard<std::mutex>     lk(mtx_);
        for (const auto &[address, frame_owner] : owners_) {
            if (frame_owner == owner && !parents_.contains(address)) {
                pending.push_back(address);
            }
        }

        while (!pending.empty()) {
            auto *address = pending.back();
            pending.pop_back();
            if (const auto frame = frame_for_locked(address); frame && frame->held_exception) {
                held.push_back(frame->held_exception);
            }
            if (const auto children = children_.find(address); children != children_.end()) {
                for (const auto &child : std::views::reverse(children->second)) {
                    pending.push_back(child.child);
                }
            }
        }
        return held;
    }

  private:
    using WeakWaiterTokens = std::vector<std::weak_ptr<WaiterTokenPtr::element_type>>;

    // Entries exist only so cancellation and has_work() can reach live
    // waits. A completed wait expires its token but leaves the entry (and,
    // with make_shared, the token's storage) behind until the frame ends.
    // Prune only when the vector is full, and keep at least half of it free
    // afterwards, so pruning costs amortised O(1) per wait.
    static void prune_expired_waiter_tokens(WeakWaiterTokens &tokens) {
        constexpr std::size_t kPruneThreshold = 16;
        if (tokens.size() < kPruneThreshold || tokens.size() != tokens.capacity()) {
            return;
        }
        std::erase_if(tokens, [](const auto &weak) { return weak.expired(); });
        if (tokens.size() > tokens.capacity() / 2) {
            tokens.reserve(tokens.capacity() * 2);
        }
    }

    struct ChildReference {
        void       *child             = nullptr;
        std::size_t parent_link_index = 0;
    };

    struct ParentReference {
        void       *parent      = nullptr;
        std::size_t child_index = 0;
    };

    struct BlockedHandle {
        std::size_t   owner    = 0;
        SuspendKind   kind     = SuspendKind::Suspended;
        std::uint64_t sequence = 0;
        std::string   reason;
        std::string   file;
        unsigned      line = 0;
    };

    [[nodiscard]] auto owner_for_locked(void *address) const -> std::size_t {
        const auto it = owners_.find(address);
        if (it == owners_.end()) {
            return kInvalidOwner;
        }
        return it->second;
    }

    [[nodiscard]] auto frame_for_locked(void *address) const -> FramePtr {
        const auto it = frames_.find(address);
        if (it == frames_.end()) {
            return {};
        }
        return it->second;
    }

    struct CanceledWork {
        std::vector<WaiterTokenPtr> tokens;
        std::vector<FramePtr>       frames;
        std::vector<Completion>     completions;

        void finish() {
            for (auto &token : tokens) {
                token->cancel();
            }
            for (auto &frame : frames) {
                frame->cancel();
            }
        }
    };

    template <typename Pred> void cancel_matching(Pred pred) {
        CanceledWork work;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            std::vector<void *>         addresses;
            for (const auto &[address, owner] : owners_) {
                if (pred(owner)) {
                    addresses.push_back(address);
                }
            }
            for (auto *address : addresses) {
                cancel_address_locked(address, work);
            }
        }
        work.finish();
    }

    void cancel_address(void *address) {
        CanceledWork work;
        {
            std::lock_guard<std::mutex> lock(mtx_);
            cancel_address_locked(address, work);
        }
        work.finish();
    }

    void cancel_address_locked(void *address, CanceledWork &work) {
        if (auto frame = frame_for_locked(address)) {
            frame->invalidate();
            work.frames.push_back(std::move(frame));
        }

        if (const auto child_it = children_.find(address); child_it != children_.end()) {
            auto children = std::move(child_it->second);
            children_.erase(child_it);
            for (const auto &child : children) {
                cancel_address_locked(child.child, work);
            }
        }
        remove_child_references_locked(address);

        const auto waiter_it = waiter_tokens_.find(address);
        if (waiter_it != waiter_tokens_.end()) {
            for (auto &weak_waiter : waiter_it->second) {
                if (auto waiter = weak_waiter.lock()) {
                    work.tokens.push_back(std::move(waiter));
                }
            }
            waiter_tokens_.erase(waiter_it);
        }

        blocked_.erase(address);
        owners_.erase(address);
        frames_.erase(address);
        std::erase_if(ready_, [&](Completion &completion) {
            if (completion.address != address) {
                return false;
            }
            work.completions.push_back(std::move(completion));
            return true;
        });
    }

    void remove_child_references_locked(void *address) {
        const auto parent_it = parents_.find(address);
        if (parent_it == parents_.end()) {
            return;
        }

        auto parents = std::move(parent_it->second);
        parents_.erase(parent_it);
        for (const auto &parent : parents) {
            const auto children_it = children_.find(parent.parent);
            if (children_it == children_.end()) {
                continue;
            }
            auto &children = children_it->second;
            if (parent.child_index >= children.size() || children[parent.child_index].child != address) {
                continue;
            }

            const std::size_t last_index = children.size() - 1;
            if (parent.child_index != last_index) {
                const auto moved_child       = children[last_index];
                children[parent.child_index] = moved_child;
                if (const auto moved_parent_it = parents_.find(moved_child.child);
                    moved_parent_it != parents_.end() && moved_child.parent_link_index < moved_parent_it->second.size()) {
                    moved_parent_it->second[moved_child.parent_link_index].child_index = parent.child_index;
                }
            }
            children.pop_back();
            if (children.empty()) {
                children_.erase(children_it);
            }
        }
    }

    void notify_wake(bool should_wake) {
        if (should_wake && wake_) {
            wake_();
        }
    }

    WakeCallback                                                                         wake_;
    Clock                                                                                now_;
    mutable std::mutex                                                                   mtx_;
    std::deque<Completion>                                                               ready_;
    std::unordered_map<void *, FramePtr>                                                 frames_;
    std::unordered_map<void *, std::size_t>                                              owners_;
    std::unordered_map<void *, std::vector<ChildReference>>                              children_;
    std::unordered_map<void *, std::vector<ParentReference>>                             parents_;
    std::unordered_map<void *, BlockedHandle>                                            blocked_;
    std::unordered_map<void *, std::vector<std::weak_ptr<WaiterTokenPtr::element_type>>> waiter_tokens_;
    gentest::detail::AsyncTimerQueue                                                     timers_;
    std::uint64_t                                                                        suspend_sequence_ = 0;
};

// Completes the message for an operation that cannot resume.
inline void append_held_exceptions(std::string &message, const std::vector<std::exception_ptr> &held) {
    for (const auto &exception : held) {
        try {
            std::rethrow_exception(exception);
        } catch (const gentest::detail::blocked_exception &e) {
            message.append("; another operation was already blocked: ").append(e.reason());
        } catch (const gentest::detail::skip_exception &) {
            message.append("; another operation already requested a skip");
        } catch (const gentest::assertion &) {
            continue; // Already among the recorded failures.
        } catch (const gentest::failure &e) {
            message.append("; another operation already failed: ").append(e.what());
        } catch (const std::exception &e) {
            message.append("; another operation already threw std::exception: ").append(e.what());
        } catch (...) { message.append("; another operation already threw an unknown exception"); }
    }
}

} // namespace gentest::runner
