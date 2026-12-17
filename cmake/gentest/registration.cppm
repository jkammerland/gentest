module;

#include "gentest/detail/generated_runtime.h"

#include <fmt/format.h>

export module gentest_registration;

static_assert(GENTEST_CASE_API_VERSION >= 7 && GENTEST_CASE_API_HAS_OWNER && GENTEST_BENCHMARK_API_VERSION >= 1);

// Only generated translation units import these bindings. Do not re-export
// the private runtime through any public gentest module.
export namespace fmt {
using ::fmt::format;
}

export namespace gentest {
using ::gentest::AsyncFixtureSetup, ::gentest::AsyncFixtureTearDown, ::gentest::awaitable, ::gentest::failure;
using ::gentest::BenchmarkExecution, ::gentest::BenchmarkTimeSource, ::gentest::Case, ::gentest::FixtureLifetime;
using ::gentest::FixtureSetup, ::gentest::FixtureTearDown, ::gentest::FrameworkPhase, ::gentest::assertion;

namespace detail {
using ::gentest::detail::AsyncTaskPtr, ::gentest::detail::CaseBodyScope, ::gentest::detail::ContextCancelHookToken;
using ::gentest::detail::BenchPhase, ::gentest::detail::FixtureHandle, ::gentest::detail::FrameworkPhaseScope;
using ::gentest::detail::make_async_task, ::gentest::detail::register_context_cancel_hook, ::gentest::detail::register_shared_fixture;
using ::gentest::detail::NoExceptionsFatalHookScope, ::gentest::detail::bench_phase, ::gentest::detail::blocked_exception;
using ::gentest::detail::preserve_local_fixture_skip, ::gentest::detail::record_bench_error, ::gentest::detail::record_failure;
using ::gentest::detail::recorded_assertion, ::gentest::detail::skip_exception, ::gentest::detail::register_cases;
using ::gentest::detail::run_async_task_blocking, ::gentest::detail::run_canceled_fixture_teardown,
    ::gentest::detail::safe_death_parameters;
using ::gentest::detail::SharedFixtureScope, ::gentest::detail::exceptions_enabled, ::gentest::detail::get_shared_fixture_typed;
using ::gentest::detail::skip_shared_fixture_unavailable, ::gentest::detail::unregister_context_cancel_hook;
} // namespace detail
} // namespace gentest
