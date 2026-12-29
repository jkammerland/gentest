#include "gentest/detail/runtime_context.h"

#include "gentest/detail/async_completion.h"
#include "gentest/detail/runtime_support.h"
#include "gentest/diagnostics.h"
#include "runner_debug.h"
#include "team/team.h"

#include <cstddef>
#include <exception>
#include <filesystem>
#include <fmt/format.h>
#include <initializer_list>
#include <ranges>

namespace gentest::detail {

struct DiagnosticContextEntry {
    std::string                                   message;
    std::source_location                          location;
    std::shared_ptr<const DiagnosticContextEntry> previous;
};

struct DiagnosticContextState {
    std::shared_ptr<const DiagnosticContextEntry> current;
};

auto clone_diagnostic_context(const std::shared_ptr<DiagnosticContextState> &source) -> std::shared_ptr<DiagnosticContextState> {
    const auto context   = current_test_storage();
    const auto inherited = source ? source : (context ? context->diagnostic_context : nullptr);
    return inherited && inherited->current ? std::make_shared<DiagnosticContextState>(*inherited) : nullptr;
}

auto current_diagnostic_context(bool create = false) -> std::shared_ptr<DiagnosticContextState> {
    const auto context = current_test_storage();
    if (!context)
        return {};
    if (auto *frame = current_async_frame(); frame && frame->framework_context.lock() == context) {
        if (create && !frame->diagnostic_context) {
            frame->diagnostic_context = clone_diagnostic_context(context->diagnostic_context);
            if (!frame->diagnostic_context)
                frame->diagnostic_context = std::make_shared<DiagnosticContextState>();
        }
        return frame->diagnostic_context;
    }
    if (create && !context->diagnostic_context)
        context->diagnostic_context = std::make_shared<DiagnosticContextState>();
    return context->diagnostic_context;
}

// Shorten a source path to start at its first `tests`, `include`, `src` or `tools`
// directory. Markers match whole path components only, so `/home/u/contests/a.cpp`
// is left alone instead of becoming `tests/a.cpp`.
std::string trim_source_path(std::string_view file) {
    std::string s = std::filesystem::path(std::string(file)).lexically_normal().generic_string();
    for (const std::string_view marker : {"tests/", "include/", "src/", "tools/"}) {
        for (std::size_t pos = s.find(marker); pos != std::string::npos; pos = s.find(marker, pos + 1)) {
            if (pos == 0 || s[pos - 1] == '/') {
                s.erase(0, pos);
                return s;
            }
        }
    }
    return s;
}

std::string loc_to_string(const std::source_location &loc) { return fmt::format("{}:{}", trim_source_path(loc.file_name()), loc.line()); }

std::string failure_site_text(std::string_view label, const std::source_location &loc) {
    return fmt::format("{:<12} failed at {}", label, loc_to_string(loc));
}

std::string failure_text(std::string_view label, const std::source_location &loc, std::string_view message) {
    std::string out = failure_site_text(label, loc);
    if (!message.empty()) {
        out.append(": ");
        out.append(message);
    }
    return out;
}

auto with_diagnostic_context(std::string message) -> std::string {
    const auto state = current_diagnostic_context();
    if (!state)
        return message;
    std::vector<const DiagnosticContextEntry *> entries;
    for (auto entry = state->current; entry; entry = entry->previous)
        entries.push_back(entry.get());
    for (const auto *entry : std::ranges::reverse_view(entries))
        message += fmt::format("\n  context: {} ({})", entry->message, loc_to_string(entry->location));
    return message;
}

namespace {

thread_local std::shared_ptr<TestContextInfo> g_current_test{};
thread_local TestContextLocalBuffer           g_current_buffer{};
thread_local CurrentContextRole               g_current_context_role   = CurrentContextRole::None;
thread_local BenchPhase                       g_bench_phase            = BenchPhase::None;
thread_local int                              g_deferred_failure_depth = 0;
thread_local std::optional<std::string>       g_bench_error{};
thread_local NoExceptionsFatalHookState       g_noexceptions_fatal_hook{};
thread_local std::source_location             g_mock_configuration_location{};

auto prepare_current_failure_buffer(std::string_view operation) -> TestContextLocalBuffer & {
    require_owner_context(operation);
    break_on_assertion_failure();
    auto  ctx    = current_test_storage();
    auto &buffer = current_buffer_storage();
    if (buffer.owner != ctx.get()) {
        flush_current_buffer_for(buffer.owner);
        buffer.owner = ctx.get();
    }
    return buffer;
}

auto normalize_failure_file(std::string file) -> std::string {
    if (!file.empty()) {
        file = trim_source_path(file);
    }
    return file;
}

auto failure_location(const std::source_location &loc) -> TestContextInfo::FailureLoc {
    return {.file = normalize_failure_file(loc.file_name() ? loc.file_name() : ""), .line = loc.line()};
}

// A measured call phase stops at its next boundary once a failure has been
// recorded, so a body failing on every iteration keeps only a bounded prefix.
constexpr std::size_t max_deferred_bench_call_failures = 8;

// Noexcept mock dispatch, destructor verification, and unwinding all defer
// framework failures until the measured call phase ends.
auto defers_bench_call_failure() -> bool {
    return bench_phase() == BenchPhase::Call && (deferred_failure_depth_storage() > 0 || std::uncaught_exceptions() > 0);
}

enum class FailureOutcome { Report, ReportCaptured, Terminate };

void append_failure(std::string msg, TestContextInfo::FailureLoc location, FailureOutcome outcome = FailureOutcome::Report) {
    auto      &buffer   = prepare_current_failure_buffer("assertion/expectation recorded");
    const bool deferred = defers_bench_call_failure();
    if (deferred && buffer.failures.size() >= max_deferred_bench_call_failures) {
        return;
    }
    auto ctx = current_test_storage();
    buffer.failures.push_back(outcome == FailureOutcome::ReportCaptured ? std::move(msg) : with_diagnostic_context(std::move(msg)));
    // The no-exceptions fatal assertion is itself the expected death. Earlier failures stay on disk.
    if (outcome != FailureOutcome::Terminate)
        record_supervised_failure(buffer.failures.back());
    team::forwardFailure(buffer.failures.back(), location.file, location.line);
    mark_context_failed(*ctx);
    buffer.failure_locations.push_back(std::move(location));
    buffer.event_lines.push_back(buffer.failures.back());
    buffer.event_kinds.push_back('F');
#if GENTEST_EXCEPTIONS_ENABLED
    if (!deferred && bench_phase() == BenchPhase::Call) {
        // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
        throw gentest::assertion(buffer.failures.back());
    }
#endif
}

} // namespace

GENTEST_RUNTIME_API auto current_test_storage() -> std::shared_ptr<TestContextInfo> & { return g_current_test; }

GENTEST_RUNTIME_API auto current_buffer_storage() -> TestContextLocalBuffer & { return g_current_buffer; }

GENTEST_RUNTIME_API auto current_context_role_storage() -> CurrentContextRole & { return g_current_context_role; }

GENTEST_RUNTIME_API auto bench_phase_storage() -> BenchPhase & { return g_bench_phase; }

GENTEST_RUNTIME_API auto deferred_failure_depth_storage() -> int & { return g_deferred_failure_depth; }

auto mock_configuration_location_storage() -> std::source_location & { return g_mock_configuration_location; }

GENTEST_RUNTIME_API auto pending_bench_error_storage() -> std::optional<std::string> & { return g_bench_error; }

GENTEST_RUNTIME_API auto noexceptions_fatal_hook_storage() -> NoExceptionsFatalHookState & { return g_noexceptions_fatal_hook; }

GENTEST_RUNTIME_API auto install_context_noexceptions_fatal_hook(NoExceptionsFatalHookState state) noexcept
    -> NoExceptionsFatalHookContextToken {
    auto ctx = current_test_storage();
    if (!ctx) {
        return {};
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    auto                        previous = ctx->noexceptions_fatal_hook;
    ctx->noexceptions_fatal_hook         = state;
    return NoExceptionsFatalHookContextToken{.owner = ctx, .previous = previous};
}

GENTEST_RUNTIME_API void restore_context_noexceptions_fatal_hook(const NoExceptionsFatalHookContextToken &token) noexcept {
    auto ctx = token.owner.lock();
    if (!ctx) {
        return;
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    ctx->noexceptions_fatal_hook = token.previous;
}

GENTEST_RUNTIME_API auto has_current_noexceptions_fatal_hook_context() noexcept -> bool {
    return static_cast<bool>(current_test_storage());
}

GENTEST_RUNTIME_API auto take_context_noexceptions_fatal_hook() noexcept -> NoExceptionsFatalHookState {
    auto ctx = current_test_storage();
    if (!ctx) {
        return {};
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    auto                        state = ctx->noexceptions_fatal_hook;
    ctx->noexceptions_fatal_hook      = {};
    return state;
}

GENTEST_RUNTIME_API auto register_context_cancel_hook(ContextCancelHookState state) noexcept -> ContextCancelHookToken {
    auto ctx = current_test_storage();
    if (!ctx || !state.hook) {
        return {};
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    const auto                  id = ++ctx->next_context_cancel_hook_id;
    ctx->context_cancel_hooks.push_back(TestContextInfo::ContextCancelHookEntry{
        .id    = id,
        .state = state,
    });
    return ContextCancelHookToken{.owner = ctx, .id = id};
}

GENTEST_RUNTIME_API void unregister_context_cancel_hook(const ContextCancelHookToken &token) noexcept {
    auto ctx = token.owner.lock();
    if (!ctx || token.id == 0) {
        return;
    }
    std::lock_guard<std::mutex> lk(ctx->mtx);
    auto                       &hooks = ctx->context_cancel_hooks;
    std::erase_if(hooks, [&](const TestContextInfo::ContextCancelHookEntry &entry) { return entry.id == token.id; });
}

GENTEST_RUNTIME_API void run_context_cancel_hooks(const std::shared_ptr<TestContextInfo> &ctx) noexcept {
    if (!ctx) {
        return;
    }
    std::vector<ContextCancelHookState> hooks;
    {
        std::lock_guard<std::mutex> lk(ctx->mtx);
        for (auto &entry : ctx->context_cancel_hooks) {
            if (entry.ran || !entry.state.hook) {
                continue;
            }
            entry.ran = true;
            hooks.push_back(entry.state);
        }
    }
    for (const auto &hook : hooks) {
        hook.hook(hook.user_data);
    }
}

GENTEST_RUNTIME_API void require_owner_context(std::string_view operation) {
    auto ctx = current_test_storage();
    if (!accepts_late_test_operation(ctx)) {
        fail_without_active_context(operation);
    }
    if (current_context_role_storage() == CurrentContextRole::Owner) {
        return;
    }
    (void)std::fprintf(stderr,
                       "gentest: fatal: %.*s from a worker context.\n"
                       "        Send the result back to the test and check it there.\n",
                       static_cast<int>(operation.size()), operation.data());
#ifndef NDEBUG
    assert(false && "gentest outcome operation from worker context");
#endif
    std::abort();
}

GENTEST_RUNTIME_API void require_not_adopted_context(std::string_view operation) {
    if (current_context_role_storage() == CurrentContextRole::Adopted) {
        (void)std::fprintf(stderr,
                           "gentest: fatal: %.*s from a worker context.\n"
                           "        Send the result back to the test and check it there.\n",
                           static_cast<int>(operation.size()), operation.data());
#ifndef NDEBUG
        assert(false && "gentest operation from worker context");
#endif
        std::abort();
    }
    const auto ctx = current_test_storage();
    if (!ctx)
        return;
    if (!accepts_late_test_operation(ctx)) {
        fail_without_active_context(operation);
    }
}

void record_failure(std::string msg) { append_failure(std::move(msg), {}); }

#if GENTEST_EXCEPTIONS_ENABLED
// Keep exception handling out of the coroutine resume function. Windows Clang
// 21 and 22 miscompile the inlined catch when the timeout result resumes it.
void record_joined_failure(const std::exception_ptr &error) {
    try {
        std::rethrow_exception(error);
    } catch (const failure &e) { record_failure(std::string("FAIL() :: ") + e.what()); }
}
#endif

void record_failure(std::string msg, const std::source_location &loc) { append_failure(std::move(msg), failure_location(loc)); }

void record_failure_at(std::string msg, std::string file, unsigned line) {
    append_failure(std::move(msg), {.file = normalize_failure_file(std::move(file)), .line = line});
}

void terminate_after_assertion(std::string_view origin, std::string diagnostic, const std::source_location &loc) {
    append_failure(std::move(diagnostic), failure_location(loc), FailureOutcome::Terminate);
    terminate_no_exceptions_fatal(origin);
}

void preserve_local_fixture_skip() {
    auto ctx = current_test();
    if (!ctx)
        return;

    std::lock_guard<std::mutex> lock(ctx->mtx);
    ctx->preserve_skip_reason = ctx->runtime_skip_requested.load(std::memory_order_relaxed);
}

void record_missing_mock_call(std::string message, const std::source_location &location) {
    require_owner_context("mock verification");
    auto ctx = current_test();
    if (ctx->preserve_skip_reason)
        return;

    // A destructor cannot tell whether the caller will catch the skip. Save
    // the diagnostic before its scope unwinds and let the runner decide.
    if (ctx->runtime_skip_requested.load(std::memory_order_relaxed) && std::uncaught_exceptions() > 0) {
        ctx->pending_mock_failures.push_back({.message = with_diagnostic_context(std::move(message)), .location = location});
        record_supervised_pending_failure(ctx->pending_mock_failures.back().message);

        // A measured call cannot skip. Stop the loop before another iteration.
        if (bench_phase() == BenchPhase::Call)
            mark_context_failed(*ctx);
        return;
    }
    record_failure(std::move(message), location);
}

void report_pending_mock_failures(TestContextInfo &ctx) {
    if (ctx.pending_mock_failures.empty())
        return;

    DeferredFailureScope deferred;
    for (auto &failure : ctx.pending_mock_failures)
        append_failure(std::move(failure.message), failure_location(failure.location), FailureOutcome::ReportCaptured);
    ctx.pending_mock_failures.clear();
}

void JoinedSkip::capture() {
    if (auto ctx = current_test()) {
        // A later sibling can request and catch a different skip before the join returns.
        if (!first_kind) {
            std::lock_guard<std::mutex> lock(ctx->mtx);
            first_kind   = ctx->runtime_skip_kind;
            first_reason = ctx->runtime_skip_reason;
        }

        append_moved(missing_calls, ctx->pending_mock_failures);
        ctx->pending_mock_failures.clear();
    }
}

void JoinedSkip::restore() {
    if (!first_kind)
        return;

    if (auto ctx = current_test()) {
        // Calls still in the context belong to siblings that caught their skip.
        report_pending_mock_failures(*ctx);
        ctx->pending_mock_failures = std::move(missing_calls);

        std::lock_guard<std::mutex> lock(ctx->mtx);
        ctx->runtime_skip_kind   = *first_kind;
        ctx->runtime_skip_reason = std::move(first_reason);
    }
}

void block_shared_fixture_unavailable(std::string_view reason) {
    request_runtime_skip(reason, TestContextInfo::RuntimeSkipKind::SharedFixtureInfra);
}

[[noreturn]] void skip_shared_fixture_unavailable(std::string_view reason, const std::source_location &loc) {
    (void)loc;
    block_shared_fixture_unavailable(reason);
#if GENTEST_EXCEPTIONS_ENABLED
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
    throw skip_exception{};
#else
    terminate_no_exceptions_fatal("gentest::detail::skip_shared_fixture_unavailable");
#endif
}

} // namespace gentest::detail

namespace gentest {

DiagnosticContext::DiagnosticContext(std::string message, const std::source_location &location) {
    detail::require_owner_context("diagnostic context created");
    state_ = detail::current_diagnostic_context(true);
    entry_ = std::make_shared<detail::DiagnosticContextEntry>(
        detail::DiagnosticContextEntry{.message = std::move(message), .location = location, .previous = state_->current});
    state_->current = entry_;
}

DiagnosticContext::~DiagnosticContext() {
    if (state_ && state_->current == entry_)
        state_->current = entry_->previous;
}

} // namespace gentest
