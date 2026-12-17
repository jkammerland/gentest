module;
#include "gentest/detail/fixture_api.h"
#include "gentest/detail/fixture_storage.h"
#include "gentest/detail/framework_phase.h"
#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/runtime_hooks.h"

#include <array>
#include <exception>
#include <span>
#include <string_view>

export module bench_registration;

static_assert(GENTEST_CASE_API_VERSION >= 7 && GENTEST_CASE_API_HAS_OWNER && GENTEST_BENCHMARK_API_VERSION >= 1);

export namespace gentest {
using ::gentest::BenchmarkExecution, ::gentest::BenchmarkTimeSource, ::gentest::Case, ::gentest::FixtureLifetime;
using ::gentest::FixtureSetup, ::gentest::FixtureTearDown, ::gentest::FrameworkPhase, ::gentest::assertion;

namespace detail {
using ::gentest::detail::BenchPhase, ::gentest::detail::FixtureHandle, ::gentest::detail::FrameworkPhaseScope;
using ::gentest::detail::NoExceptionsFatalHookScope, ::gentest::detail::bench_phase, ::gentest::detail::blocked_exception;
using ::gentest::detail::preserve_local_fixture_skip, ::gentest::detail::record_bench_error, ::gentest::detail::record_failure;
using ::gentest::detail::recorded_assertion, ::gentest::detail::skip_exception, ::gentest::detail::register_cases;
} // namespace detail
} // namespace gentest
