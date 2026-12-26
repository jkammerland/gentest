module;

#include "gentest/detail/generated_runtime.h"

#include <array>
#include <exception>
#include <fmt/format.h>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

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
// Only the names spelled by the generated wrappers need to be visible.
namespace registration_std {
using std::addressof, std::array, std::current_exception, std::exception, std::exception_ptr;
using std::is_base_of_v, std::move, std::rethrow_exception, std::size_t;
using std::span, std::string, std::string_view;
} // namespace registration_std

using ::gentest::detail::AsyncTaskPtr, ::gentest::detail::CaseBodyScope, ::gentest::detail::ContextCancelHookToken;
using ::gentest::detail::BenchPhase, ::gentest::detail::FixtureHandle, ::gentest::detail::FrameworkPhaseScope;
using ::gentest::detail::make_async_task, ::gentest::detail::register_context_cancel_hook, ::gentest::detail::register_shared_fixture;
using ::gentest::detail::NoExceptionsFatalHookScope, ::gentest::detail::bench_phase, ::gentest::detail::blocked_exception;
using ::gentest::detail::preserve_local_fixture_skip, ::gentest::detail::record_bench_error, ::gentest::detail::record_failure;
using ::gentest::detail::recorded_assertion, ::gentest::detail::skip_exception, ::gentest::detail::register_cases;
using ::gentest::detail::run_async_task_blocking, ::gentest::detail::run_canceled_fixture_teardown,
    ::gentest::detail::safe_death_parameters, ::gentest::detail::safe_sync_result;
using ::gentest::detail::SharedFixtureScope, ::gentest::detail::exceptions_enabled, ::gentest::detail::get_shared_fixture_typed;
using ::gentest::detail::skip_shared_fixture_unavailable, ::gentest::detail::unregister_context_cancel_hook;
using ::gentest::detail::block_shared_fixture_unavailable;
} // namespace detail
} // namespace gentest
