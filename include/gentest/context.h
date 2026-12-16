#pragma once

#include "gentest/detail/runtime_base.h"
#include "gentest/log_sink.h"
#include "gentest/notification.h"

#include <memory>
#include <source_location>
#include <stop_token>
#include <string_view>
#include <utility>

namespace gentest {

// The handle follows the current test context and never falls back to another case.
[[nodiscard]] GENTEST_RUNTIME_API auto currentNotifier() noexcept -> Notifier;

class CurrentContext;

namespace detail {
struct CurrentContextAccess;
struct TestContextInfo;
} // namespace detail

// A copyable handle to a test's context.
class CurrentContext {
  public:
    CurrentContext() noexcept = default;

    [[nodiscard]] explicit                 operator bool() const noexcept { return static_cast<bool>(ctx_); }
    [[nodiscard]] GENTEST_RUNTIME_API auto stop_token() const noexcept -> std::stop_token;
    [[nodiscard]] GENTEST_RUNTIME_API auto stop_requested() const noexcept -> bool;

  private:
    friend struct detail::CurrentContextAccess;
    friend GENTEST_RUNTIME_API auto get_current_context() -> CurrentContext;

    explicit CurrentContext(std::shared_ptr<detail::TestContextInfo> ctx, bool captured_during_stop) noexcept
        : ctx_(std::move(ctx)), captured_during_stop_(captured_during_stop) {}

    std::shared_ptr<detail::TestContextInfo> ctx_{};
    bool                                     captured_during_stop_ = false;
};

// Legacy context spelling. Prefer TestContext; stop_token() separately exposes cooperative cancellation.
using CurrentToken = CurrentContext;

struct CurrentContextLease;

[[nodiscard]] GENTEST_RUNTIME_API auto get_current_context() -> CurrentContext;
[[nodiscard]] GENTEST_RUNTIME_API auto set_current_context(CurrentContext context) -> CurrentContextLease;
[[nodiscard]] GENTEST_RUNTIME_API auto get_current_token() -> CurrentToken;
[[nodiscard]] GENTEST_RUNTIME_API auto set_current_token(CurrentToken context) -> CurrentContextLease;

struct [[nodiscard]] CurrentContextLease {
    CurrentContextLease(const CurrentContextLease &)            = delete;
    CurrentContextLease &operator=(const CurrentContextLease &) = delete;
    CurrentContextLease(CurrentContextLease &&)                 = delete;
    CurrentContextLease &operator=(CurrentContextLease &&)      = delete;

    GENTEST_RUNTIME_API ~CurrentContextLease();

  private:
    friend auto set_current_context(CurrentContext context) -> CurrentContextLease;

    GENTEST_RUNTIME_API explicit CurrentContextLease(CurrentContext context);

    CurrentContext             previous_{};
    CurrentContext             leased_{};
    detail::CurrentContextRole previous_role_;
};

using TestContext  = CurrentContext;
using ContextGuard = CurrentContextLease;

[[nodiscard]] inline auto current_context() -> TestContext { return get_current_context(); }

// Keep the guard alive while using the context on this thread.
[[nodiscard]] inline auto use_context(TestContext context) -> ContextGuard { return set_current_context(std::move(context)); }

// Lightweight per-test logging. Messages are captured on the active test and
// immediately forwarded to registered log sinks.
GENTEST_RUNTIME_API void log(std::string_view message);

[[noreturn]] GENTEST_RUNTIME_API void skip(std::string_view reason = {}, const std::source_location &loc = std::source_location::current());

inline void skip_if(bool condition, std::string_view reason = {}, const std::source_location &loc = std::source_location::current()) {
    if (condition) {
        skip(reason, loc);
    }
}

GENTEST_RUNTIME_API void xfail(std::string_view reason = {}, const std::source_location &loc = std::source_location::current());

inline void xfail_if(bool condition, std::string_view reason = {}, const std::source_location &loc = std::source_location::current()) {
    if (condition) {
        xfail(reason, loc);
    }
}

} // namespace gentest
