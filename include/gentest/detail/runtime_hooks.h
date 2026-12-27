#pragma once

#include "gentest/detail/runtime_base.h"

#include <cstddef>
#include <exception>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace gentest::detail {

struct TestContextInfo;

inline constexpr bool exceptions_enabled = GENTEST_EXCEPTIONS_ENABLED != 0;

// Skip is a framework control signal and must bypass user std::exception handlers.
struct skip_exception {};

struct PendingMockFailure {
    std::string          message;
    std::source_location location;
};

enum class RuntimeSkipKind { User, SharedFixtureInfra };

// A join propagates the first skip and holds all skipped inputs' missing calls.
struct JoinedSkip {
    std::optional<RuntimeSkipKind>  first_kind;
    std::string                     first_reason;
    std::vector<PendingMockFailure> missing_calls;

    GENTEST_RUNTIME_API void capture();
    GENTEST_RUNTIME_API void restore();
};

// Generated local cleanup propagates the first skip after all armed hooks return.
GENTEST_RUNTIME_API void preserve_local_fixture_skip();

GENTEST_RUNTIME_API void record_missing_mock_call(std::string message, const std::source_location &location);

// Xlib defines None as a macro.
#pragma push_macro("None")
#undef None
enum class BenchPhase {
    None,
    Setup,
    Call,
    Teardown,
};
#pragma pop_macro("None")

GENTEST_RUNTIME_API auto bench_phase_storage() -> BenchPhase &;
GENTEST_RUNTIME_API auto pending_bench_error_storage() -> std::optional<std::string> &;

struct BenchPhaseScope {
    BenchPhase prev;
    explicit BenchPhaseScope(BenchPhase next) : prev(bench_phase_storage()) { bench_phase_storage() = next; }
    ~BenchPhaseScope() { bench_phase_storage() = prev; }
};

inline BenchPhase bench_phase() { return bench_phase_storage(); }

GENTEST_RUNTIME_API auto deferred_failure_depth_storage() -> int &;

// Generated noexcept mock methods and destructors use this scope to record
// expectation failures for the executor to report after a measured call.
struct DeferredFailureScope {
    DeferredFailureScope() noexcept { ++deferred_failure_depth_storage(); }
    ~DeferredFailureScope() { --deferred_failure_depth_storage(); }
    DeferredFailureScope(const DeferredFailureScope &)            = delete;
    DeferredFailureScope &operator=(const DeferredFailureScope &) = delete;
};

// An empty diagnostic still represents a failed measurement.
inline void record_bench_error(std::string msg) {
    auto &error = pending_bench_error_storage();
    if (!error) {
        error.emplace(std::move(msg));
    }
}

inline void clear_bench_error() { pending_bench_error_storage().reset(); }

inline std::optional<std::string> take_bench_error() { return std::exchange(pending_bench_error_storage(), std::nullopt); }

using NoExceptionsFatalHook = void (*)(void *) noexcept;

struct NoExceptionsFatalHookState {
    NoExceptionsFatalHook hook      = nullptr;
    void                 *user_data = nullptr;
};

struct NoExceptionsFatalHookContextToken {
    std::weak_ptr<TestContextInfo> owner;
    NoExceptionsFatalHookState     previous{};
};

using ContextCancelHook = void (*)(void *) noexcept;

struct ContextCancelHookState {
    ContextCancelHook hook      = nullptr;
    void             *user_data = nullptr;
};

struct ContextCancelHookToken {
    std::weak_ptr<TestContextInfo> owner;
    std::size_t                    id = 0;
};

GENTEST_RUNTIME_API auto noexceptions_fatal_hook_storage() -> NoExceptionsFatalHookState &;
GENTEST_RUNTIME_API auto install_context_noexceptions_fatal_hook(NoExceptionsFatalHookState state) noexcept
    -> NoExceptionsFatalHookContextToken;
GENTEST_RUNTIME_API void restore_context_noexceptions_fatal_hook(const NoExceptionsFatalHookContextToken &token) noexcept;
GENTEST_RUNTIME_API auto has_current_noexceptions_fatal_hook_context() noexcept -> bool;
GENTEST_RUNTIME_API auto take_context_noexceptions_fatal_hook() noexcept -> NoExceptionsFatalHookState;
GENTEST_RUNTIME_API auto register_context_cancel_hook(ContextCancelHookState state) noexcept -> ContextCancelHookToken;
GENTEST_RUNTIME_API void unregister_context_cancel_hook(const ContextCancelHookToken &token) noexcept;
GENTEST_RUNTIME_API void run_context_cancel_hooks(const std::shared_ptr<TestContextInfo> &ctx) noexcept;
GENTEST_RUNTIME_API void require_owner_context(std::string_view operation);
GENTEST_RUNTIME_API void require_not_adopted_context(std::string_view operation);

GENTEST_RUNTIME_API auto mock_configuration_location_storage() -> std::source_location &;

struct MockConfigurationLocationScope {
    std::source_location previous;
    explicit MockConfigurationLocationScope(const std::source_location &location)
        : previous(std::exchange(mock_configuration_location_storage(), location)) {}
    ~MockConfigurationLocationScope() { mock_configuration_location_storage() = previous; }
    MockConfigurationLocationScope(const MockConfigurationLocationScope &)            = delete;
    MockConfigurationLocationScope &operator=(const MockConfigurationLocationScope &) = delete;
};

struct NoExceptionsFatalHookScope {
    NoExceptionsFatalHookState        previous{};
    NoExceptionsFatalHookContextToken context_previous{};
    bool                              context_hook_installed = false;

    explicit NoExceptionsFatalHookScope(NoExceptionsFatalHook hook, void *user_data) noexcept
        : context_previous(install_context_noexceptions_fatal_hook(NoExceptionsFatalHookState{
              .hook      = hook,
              .user_data = user_data,
          })),
          context_hook_installed(!context_previous.owner.expired()) {
        if (context_hook_installed) {
            return;
        }
        previous                          = noexceptions_fatal_hook_storage();
        noexceptions_fatal_hook_storage() = NoExceptionsFatalHookState{
            .hook      = hook,
            .user_data = user_data,
        };
    }

    NoExceptionsFatalHookScope(const NoExceptionsFatalHookScope &)            = delete;
    NoExceptionsFatalHookScope &operator=(const NoExceptionsFatalHookScope &) = delete;

    ~NoExceptionsFatalHookScope() {
        restore_context_noexceptions_fatal_hook(context_previous);
        if (!context_hook_installed) {
            noexceptions_fatal_hook_storage() = previous;
        }
    }
};

inline void run_noexceptions_fatal_hook() noexcept {
    const bool has_context = has_current_noexceptions_fatal_hook_context();
    auto       state       = take_context_noexceptions_fatal_hook();
    if (!has_context && !state.hook) {
        state = noexceptions_fatal_hook_storage();
    }
    noexceptions_fatal_hook_storage() = {};
    if (!state.hook) {
        return;
    }
    state.hook(state.user_data);
}

GENTEST_RUNTIME_API void record_failure(std::string msg);

#if GENTEST_EXCEPTIONS_ENABLED
GENTEST_RUNTIME_API void record_joined_failure(const std::exception_ptr &error);
#endif

} // namespace gentest::detail
