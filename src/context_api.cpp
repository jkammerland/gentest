#include "gentest/context.h"
#include "gentest/detail/async_completion.h"
#include "gentest/detail/runtime_context.h"
#include "team/team.h"

#include <cstdio>
#include <exception>
#include <mutex>
#include <string>
#include <vector>

namespace gentest {
namespace detail {

struct CurrentContextAccess {
    [[nodiscard]] static auto get(const CurrentContext &context) noexcept -> const std::shared_ptr<TestContextInfo> & {
        return context.ctx_;
    }

    static bool captured_during_stop(const CurrentContext &context) noexcept { return context.captured_during_stop_; }
};

} // namespace detail

namespace {

[[nodiscard]] auto context_info(const CurrentContext &context) noexcept -> const std::shared_ptr<detail::TestContextInfo> & {
    return detail::CurrentContextAccess::get(context);
}

auto acquire_adopted_context(const CurrentContext &context) -> bool {
    if (!context) {
        return false;
    }
    const auto                 &ctx = context_info(context);
    std::lock_guard<std::mutex> lk(ctx->adopted_mtx);

    const auto state = ctx->state.load(std::memory_order_acquire);
    if (state == detail::ContextState::Closed)
        return false;

    // A fresh callback handoff can start work from zero. An older token can
    // only nest on the active thread or join an outstanding lease during stop.
    if (state != detail::ContextState::Running && ctx->adopted_contexts.load(std::memory_order_relaxed) == 0) {
        if (state == detail::ContextState::Draining ||
            (detail::current_test_storage() != ctx && !detail::CurrentContextAccess::captured_during_stop(context)))
            return false;
    }

    ctx->adopted_contexts.fetch_add(1, std::memory_order_acq_rel);
    return true;
}

[[nodiscard]] auto release_adopted_context(const CurrentContext &context) noexcept -> bool {
    if (!context) {
        return false;
    }
    const auto                 &ctx = context_info(context);
    std::lock_guard<std::mutex> lk(ctx->adopted_mtx);

    // Publish the last worker and the zero count together to the owning batch.
    // Other wake listeners can delay notification past the next fail-fast decision.
    if (ctx->state.load(std::memory_order_acquire) == detail::ContextState::Draining &&
        ctx->adopted_contexts.load(std::memory_order_relaxed) == 1) {
        for (const auto &listener : ctx->adopted_release_wakes) {
            if (const auto batch = listener.lock(); batch && batch->track_contexts) {
                std::lock_guard batch_lock(batch->mtx);
                batch->changed_contexts.push_back(ctx.get());
                return ctx->adopted_contexts.fetch_sub(1, std::memory_order_acq_rel) == 1;
            }
        }
    }

    return ctx->adopted_contexts.fetch_sub(1, std::memory_order_acq_rel) == 1;
}

} // namespace

auto CurrentContext::stop_token() const noexcept -> std::stop_token {
    if (!ctx_) {
        return {};
    }
    return ctx_->stop_source.get_token();
}

auto CurrentContext::stop_requested() const noexcept -> bool { return stop_token().stop_requested(); }

auto currentNotifier() noexcept -> Notifier { return detail::context_notifier(detail::current_test_storage()); }

auto get_current_context() -> CurrentContext {
    auto       ctx         = detail::current_test();
    const bool during_stop = ctx && ctx->state.load(std::memory_order_acquire) == detail::ContextState::DispatchingStop;
    return CurrentContext(std::move(ctx), during_stop);
}

auto set_current_context(CurrentContext context) -> CurrentContextLease { return CurrentContextLease(std::move(context)); }

auto get_current_token() -> CurrentToken { return get_current_context(); }

auto set_current_token(CurrentToken context) -> CurrentContextLease { return set_current_context(std::move(context)); }

CurrentContextLease::CurrentContextLease(CurrentContext context)
    : previous_(get_current_context()), leased_(std::move(context)), previous_role_(detail::current_context_role()) {
    const auto role = leased_ ? detail::CurrentContextRole::Adopted : detail::CurrentContextRole::None;
    if (!acquire_adopted_context(leased_))
        leased_ = {};

    try {
        detail::set_current_test(context_info(leased_), role);
    } catch (...) {
        if (release_adopted_context(leased_)) {
            detail::notify_adopted_contexts_released(*context_info(leased_));
        }
        throw;
    }
}

CurrentContextLease::~CurrentContextLease() {
    detail::set_current_test(context_info(previous_), previous_role_);
    if (release_adopted_context(leased_)) {
        // Only the owner knows when stop callbacks and exception reporting are complete.
        detail::notify_adopted_contexts_released(*context_info(leased_));
    }
}

void log(std::string_view message) {
    auto ctx = detail::current_test_storage();
    if (!detail::accepts_late_test_operation(ctx)) {
        detail::fail_without_active_context("log called");
    }
    // The test logs it, so that its logs are together and each sink gets them once.
    if (detail::team::forwardLog(message))
        return;

    std::vector<std::string>  recent_logs;
    std::size_t               log_count      = 0;
    void                     *observer_state = nullptr;
    detail::TestLogObserverFn observer       = nullptr;
    std::size_t               observer_id    = 0;
    {
        // Capture at emission so worker lease release order cannot reorder the log.
        std::lock_guard<std::mutex> lk(ctx->mtx);
        ctx->logs.emplace_back(message);
        ++ctx->log_count;
        log_count = ctx->log_count;
        if (ctx->recent_log_limit != 0) {
            ctx->recent_logs.emplace_back(message);
            while (ctx->recent_logs.size() > ctx->recent_log_limit) {
                ctx->recent_logs.erase(ctx->recent_logs.begin());
            }
        } else {
            ctx->recent_logs.clear();
        }
        recent_logs    = ctx->recent_logs;
        observer_state = ctx->log_observer_state;
        observer       = ctx->log_observer;
        observer_id    = ctx->log_observer_id;
    }
    if (observer) {
        observer(observer_state, observer_id, recent_logs, log_count);
    }
    detail::dispatch_log_to_sinks(message);
}

[[noreturn]] void skip(std::string_view reason, const std::source_location &loc) {
    (void)loc;
    // A skip throws through the caller. A coroutine compiled without exception
    // handling would be left at a stale suspension point and cannot be destroyed.
    if (const auto *frame = detail::current_async_frame(); frame && !frame->catches_exceptions()) {
        (void)std::fputs("gentest: fatal: gentest::skip() in a coroutine requires exceptions\n", stderr);
        (void)std::fflush(stderr);
        std::terminate();
    }

    detail::request_runtime_skip(reason, detail::TestContextInfo::RuntimeSkipKind::User);
#if GENTEST_EXCEPTIONS_ENABLED
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
    throw detail::skip_exception{};
#else
    ::gentest::detail::terminate_no_exceptions_fatal("gentest::skip");
#endif
}

void xfail(std::string_view reason, const std::source_location &loc) {
    detail::require_owner_context("xfail called");
    if (detail::team::rejectInTeamProcess("xfail()", loc))
        return;
    auto                        ctx = detail::current_test_storage();
    std::lock_guard<std::mutex> lk(ctx->mtx);
    ctx->xfail_requested = true;
    if (!reason.empty()) {
        ctx->xfail_reason = std::string(reason);
    }
}

} // namespace gentest
