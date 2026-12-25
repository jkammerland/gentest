#pragma once

#include "gentest/detail/runtime_base.h"
#include "gentest/detail/runtime_support.h"
#include "gentest/framework_events.h"

#include <algorithm>
#include <atomic>
#include <cassert>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <iterator>
#include <memory>
#include <mutex>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace gentest::detail {

using TestLogObserverFn        = void (*)(void *, std::size_t, const std::vector<std::string> &, std::size_t) noexcept;
using DefaultStdoutLogWriterFn = void (*)(void *, std::string_view) noexcept;

enum class ContextState : unsigned char {
    Running,
    DispatchingStop,
    Draining,
    Closed,
};

struct RecordingTarget;
struct DiagnosticContextState;
struct TemporaryDirectoryState;

struct TestContextInfo {
    std::shared_ptr<FrameworkSubject>                     framework_subject;
    bool                                                  framework_subject_owner = false;
    std::shared_ptr<RecordingTarget>                      recording;
    std::shared_ptr<DiagnosticContextState>               diagnostic_context;
    std::vector<std::shared_ptr<TemporaryDirectoryState>> temporary_directories;
    std::string                                           display_name;
    std::vector<std::string>                              failures;
    std::vector<std::string>                              hook_failures; // Every failure of blocking async hooks, for shared fixtures.
    struct FailureLoc {
        std::string file;
        unsigned    line = 0;
    };
    std::vector<FailureLoc>  failure_locations;
    std::vector<std::string> logs;
    // Chronological event stream for failure reporting.
    // kind: 'F' failure
    std::vector<std::string> event_lines;
    std::vector<char>        event_kinds;
    std::vector<std::string> recent_logs;
    std::mutex               mtx;
    std::mutex               adopted_mtx;
    std::condition_variable  adopted_cv;
    struct AdoptedReleaseWake {
        void notify_one() noexcept {
            {
                std::lock_guard<std::mutex> lk(mtx);
                ++generation;
            }
            cv.notify_one();
        }

        void notify_all(const TestContextInfo &ctx) noexcept {
            {
                std::lock_guard<std::mutex> lk(mtx);
                ++generation;
                // The runner can observe the last lease decrement and close the case
                // before this notification arrives. The scheduler still needs to retire it.
                if (track_contexts && ctx.state.load(std::memory_order_acquire) != ContextState::Running) {
                    changed_contexts.push_back(&ctx);
                }
            }
            cv.notify_all();
        }

        std::mutex              mtx;
        std::condition_variable cv;
        std::uint64_t           generation = 0;

        // Only batch schedulers need to identify the owner of a worker notification.
        bool                                 track_contexts = false;
        std::vector<const TestContextInfo *> changed_contexts;
    };
    std::vector<std::weak_ptr<AdoptedReleaseWake>> adopted_release_wakes;
    NoExceptionsFatalHookState                     noexceptions_fatal_hook;
    struct ContextCancelHookEntry {
        std::size_t            id = 0;
        ContextCancelHookState state;
        bool                   ran = false;
    };
    std::vector<ContextCancelHookEntry> context_cancel_hooks;
    std::size_t                         next_context_cancel_hook_id = 0;
    std::stop_source                    stop_source{};
    std::atomic<ContextState>           state{ContextState::Closed};
    std::atomic<bool>                   has_failures{false};
    bool                                admits_first_guards = false; // Guarded by adopted_mtx.
    std::atomic<std::size_t>            adopted_contexts{0};
    std::size_t                         log_count           = 0;
    std::size_t                         recent_log_limit    = 0;
    std::atomic<bool>                   suppress_stdout_log = false;
    std::atomic<bool>                   buffer_stdout_log   = false; // Set in timed calls, which must not pay for a write per message.
    void                               *log_observer_state  = nullptr;
    TestLogObserverFn                   log_observer        = nullptr;
    std::size_t                         log_observer_id     = 0;

    // Threads that gave their guard back while admits_first_guards was set.
    std::vector<std::thread::id> released_after_cancel;

    std::atomic<bool> runtime_skip_requested{false};
    bool              preserve_skip_reason = false;
    std::string       runtime_skip_reason;
    enum class RuntimeSkipKind {
        User,
        SharedFixtureInfra,
    };
    RuntimeSkipKind runtime_skip_kind{RuntimeSkipKind::User};

    bool        xfail_requested{false};
    std::string xfail_reason;
};

struct TestContextLocalBuffer {
    TestContextInfo *owner = nullptr;

    std::vector<std::string>                 failures;
    std::vector<TestContextInfo::FailureLoc> failure_locations;
    std::vector<std::string>                 logs;
    std::vector<std::string>                 event_lines;
    std::vector<char>                        event_kinds;

    bool empty() const {
        return failures.empty() && failure_locations.empty() && logs.empty() && event_lines.empty() && event_kinds.empty();
    }

    void clear() {
        failures.clear();
        failure_locations.clear();
        logs.clear();
        event_lines.clear();
        event_kinds.clear();
    }
};

GENTEST_RUNTIME_API auto current_test_storage() -> std::shared_ptr<TestContextInfo> &;
GENTEST_RUNTIME_API auto current_buffer_storage() -> TestContextLocalBuffer &;
GENTEST_RUNTIME_API auto current_context_role_storage() -> CurrentContextRole &;
GENTEST_RUNTIME_API void dispatch_log_to_sinks(std::string_view message) noexcept;
GENTEST_RUNTIME_API void write_default_stdout_log(std::string_view message) noexcept;
GENTEST_RUNTIME_API void install_default_stdout_log_writer(void *state, DefaultStdoutLogWriterFn writer) noexcept;
GENTEST_RUNTIME_API void remove_default_stdout_log_writer(void *state, DefaultStdoutLogWriterFn writer) noexcept;

class DefaultStdoutLogWriterScope {
  public:
    DefaultStdoutLogWriterScope(void *state, DefaultStdoutLogWriterFn writer) noexcept;
    DefaultStdoutLogWriterScope(const DefaultStdoutLogWriterScope &)            = delete;
    DefaultStdoutLogWriterScope &operator=(const DefaultStdoutLogWriterScope &) = delete;
    ~DefaultStdoutLogWriterScope();

  private:
    void                    *state_  = nullptr;
    DefaultStdoutLogWriterFn writer_ = nullptr;
};

[[noreturn]] inline void fail_without_active_context(std::string_view operation) {
    (void)std::fprintf(stderr,
                       "gentest: fatal: %.*s without an active test context.\n"
                       "        Did you forget to set the current context in this thread/coroutine?\n",
                       static_cast<int>(operation.size()), operation.data());
#ifndef NDEBUG
    assert(false && "gentest operation without an active test context");
#endif
    std::abort();
}

template <class T> inline void append_moved(std::vector<T> &dst, std::vector<T> &src) {
    // Let push_back grow capacity geometrically across repeated small flushes.
    std::move(src.begin(), src.end(), std::back_inserter(dst));
}

inline void flush_current_buffer_for(TestContextInfo *ctx) {
    auto &buffer = current_buffer_storage();
    if (!ctx || buffer.owner != ctx || buffer.empty())
        return;

    std::lock_guard<std::mutex> lk(ctx->mtx);
    append_moved(ctx->failures, buffer.failures);
    append_moved(ctx->failure_locations, buffer.failure_locations);
    append_moved(ctx->logs, buffer.logs);
    append_moved(ctx->event_lines, buffer.event_lines);
    append_moved(ctx->event_kinds, buffer.event_kinds);
    buffer.clear();
}

inline void set_current_test(std::shared_ptr<TestContextInfo> ctx, CurrentContextRole role) {
    auto &current_test = current_test_storage();
    auto &buffer       = current_buffer_storage();
    if (current_test) {
        flush_current_buffer_for(current_test.get());
    }
    // A rejected lease still has worker restrictions, with no active reporting context.
    current_test                   = std::move(ctx);
    current_context_role_storage() = role;
    buffer.owner                   = current_test ? current_test.get() : nullptr;
}

// Xlib defines None as a macro.
#pragma push_macro("None")
#undef None
inline void set_current_test(std::shared_ptr<TestContextInfo> ctx) {
    const auto role = ctx ? CurrentContextRole::Owner : CurrentContextRole::None;
    set_current_test(std::move(ctx), role);
}
#pragma pop_macro("None")

inline std::shared_ptr<TestContextInfo> current_test() { return current_test_storage(); }
inline CurrentContextRole               current_context_role() { return current_context_role_storage(); }

inline void notify_context_progress(TestContextInfo &ctx) noexcept;

inline void start_context(TestContextInfo &ctx) noexcept {
    ctx.stop_source = std::stop_source{};
    ctx.suppress_stdout_log.store(false, std::memory_order_release);
    ctx.state.store(ContextState::Running, std::memory_order_release);
}

inline void request_context_stop(TestContextInfo &ctx) noexcept {
    auto expected = ContextState::Running;
    if (!ctx.state.compare_exchange_strong(expected, ContextState::DispatchingStop)) {
        return;
    }

    auto      &role_storage  = current_context_role_storage();
    const auto previous_role = role_storage;
    const bool current_owner = current_test_storage().get() == &ctx;
    const bool override_role = current_owner && previous_role == CurrentContextRole::Owner;
    if (override_role) {
        role_storage = CurrentContextRole::Adopted;
    }
    (void)ctx.stop_source.request_stop();
    if (override_role) {
        role_storage = previous_role;
    }

    // Stop callbacks can start the first worker. Once dispatch returns, serialize
    // the end of first-lease admission with any acquisition already in progress.
    {
        std::lock_guard<std::mutex> lk(ctx.adopted_mtx);
        ctx.state.store(ContextState::Draining, std::memory_order_release);
    }
    notify_context_progress(ctx);
}

// Call before the stop request that cancels a suspended case. While its frame
// exists, a worker may still take its first guard, but none after giving one back.
inline void admit_first_guards(TestContextInfo &ctx) {
    std::lock_guard<std::mutex> lk(ctx.adopted_mtx);
    if (ctx.state.load(std::memory_order_acquire) == ContextState::Running) {
        ctx.admits_first_guards = true;
    }
}

inline bool accepts_late_test_operation(const std::shared_ptr<TestContextInfo> &ctx) {
    if (!ctx) {
        return false;
    }
    return ctx->state.load(std::memory_order_acquire) != ContextState::Closed;
}

inline void close_context_to_late_operations(TestContextInfo &ctx) noexcept {
    ctx.state.store(ContextState::Closed, std::memory_order_release);
}

struct IgnoreAdoptedContextWait {
    void operator()() const noexcept {}
};

template <typename OnWaiting = IgnoreAdoptedContextWait>
inline void wait_for_adopted_contexts(const std::shared_ptr<TestContextInfo> &ctx, OnWaiting on_waiting = {}) {
    if (!ctx)
        return;
    // Intentional barrier: test/phase completion waits for all adopted contexts
    // to be released. If adopted work is leaked (for example detached/stuck),
    // completion blocks by design to preserve one-shot outcome accounting.
    std::unique_lock<std::mutex> lk(ctx->adopted_mtx);
    ctx->adopted_cv.wait(lk, [&] {
        if (ctx->adopted_contexts.load(std::memory_order_acquire) == 0) {
            return true;
        }

        // Observation runs under adopted_mtx, before the wait unlocks it. The
        // observer must not acquire or release a lease on this context.
        on_waiting();
        return false;
    });
}

inline void clear_context_noexceptions_fatal_hook(const std::shared_ptr<TestContextInfo> &ctx) {
    if (!ctx) {
        return;
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    ctx->noexceptions_fatal_hook = {};
}

inline void register_adopted_release_wake(const std::shared_ptr<TestContextInfo>                     &ctx,
                                          const std::shared_ptr<TestContextInfo::AdoptedReleaseWake> &wake) {
    if (!ctx || !wake) {
        return;
    }
    std::lock_guard<std::mutex> lk(ctx->adopted_mtx);
    auto                       &wakes = ctx->adopted_release_wakes;
    for (auto it = wakes.begin(); it != wakes.end();) {
        if (it->expired()) {
            it = wakes.erase(it);
        } else {
            ++it;
        }
    }
    wakes.push_back(wake);
}

inline auto collect_adopted_release_wakes(TestContextInfo &ctx) -> std::vector<std::shared_ptr<TestContextInfo::AdoptedReleaseWake>> {
    std::vector<std::shared_ptr<TestContextInfo::AdoptedReleaseWake>> wakes;

    std::lock_guard<std::mutex> lk(ctx.adopted_mtx);
    auto                       &registered_wakes = ctx.adopted_release_wakes;
    for (auto it = registered_wakes.begin(); it != registered_wakes.end();) {
        if (auto wake = it->lock()) {
            wakes.push_back(std::move(wake));
            ++it;
        } else {
            it = registered_wakes.erase(it);
        }
    }

    return wakes;
}

inline void notify_context_progress(TestContextInfo &ctx) noexcept {
    auto wakes = collect_adopted_release_wakes(ctx);
    for (auto &wake : wakes) {
        wake->notify_all(ctx);
    }
}

inline void notify_adopted_contexts_released(TestContextInfo &ctx) noexcept {
    notify_context_progress(ctx);
    ctx.adopted_cv.notify_all();
}

inline void mark_context_failed(TestContextInfo &ctx) noexcept {
    if (!ctx.has_failures.exchange(true, std::memory_order_acq_rel)) {
        notify_context_progress(ctx);
    }
}

inline std::string first_recorded_failure(const std::shared_ptr<TestContextInfo> &ctx) {
    if (!ctx)
        return {};

    std::lock_guard<std::mutex> lk(ctx->mtx);
    if (ctx->failures.empty()) {
        return {};
    }
    return ctx->failures.front();
}

// Every recorded failure in order, then what ended the phase. A failed assertion
// is already recorded, so its caller passes no cause.
inline std::string join_recorded_failures(const std::shared_ptr<TestContextInfo> &ctx, std::string_view cause = {}) {
    std::string text;
    const auto  append = [&](std::string_view part) {
        if (part.empty())
            return;
        if (!text.empty())
            text.append("; ");
        text.append(part);
    };

    if (ctx) {
        std::lock_guard<std::mutex> lk(ctx->mtx);
        for (const auto &failure : ctx->failures)
            append(failure);
    }
    append(cause);
    return text;
}

inline void request_runtime_skip(std::string_view reason, TestContextInfo::RuntimeSkipKind kind) {
    require_owner_context("skip called");
    auto                        ctx = current_test_storage();
    std::lock_guard<std::mutex> lk(ctx->mtx);
    if (ctx->preserve_skip_reason)
        return;
    ctx->runtime_skip_requested.store(true, std::memory_order_relaxed);
    ctx->runtime_skip_reason = std::string(reason);
    ctx->runtime_skip_kind   = kind;
}

} // namespace gentest::detail
