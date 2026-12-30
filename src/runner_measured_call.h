#pragma once

#include "runner_context_scope.h"
#include "runner_measured_executor.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <fmt/format.h>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>

namespace gentest::runner::detail {

inline void capture_first_failure_location(const std::shared_ptr<gentest::detail::TestContextInfo> &ctxinfo,
                                           MeasurementCaseFailure                                  &failure) {
    if (!failure.source_file.empty() && failure.source_line != 0) {
        return;
    }

    std::scoped_lock lk(ctxinfo->mtx);
    const auto       location = std::ranges::find_if(ctxinfo->failure_locations,
                                                     [](const auto &candidate) { return !candidate.file.empty() && candidate.line != 0; });
    if (location != ctxinfo->failure_locations.end()) {
        failure.source_file = location->file;
        failure.source_line = location->line;
    }
}

inline void capture_measured_logs(const std::shared_ptr<gentest::detail::TestContextInfo> &ctxinfo, MeasurementCaseFailure &failure) {
    if (!failure.capture_logs) {
        return;
    }
    std::scoped_lock lk(ctxinfo->mtx);
    failure.logs.insert(failure.logs.end(), ctxinfo->logs.begin(), ctxinfo->logs.end());
}

// Each phase and epoch has its own context, so requests that concern the whole case are carried over.
inline void capture_outcome_requests(const std::shared_ptr<gentest::detail::TestContextInfo> &ctxinfo, MeasurementCaseFailure &failure) {
    std::scoped_lock lk(ctxinfo->mtx);
    failure.skip_requested = failure.skip_requested || ctxinfo->runtime_skip_requested.load(std::memory_order_relaxed);
    failure.xfail_refused  = failure.xfail_refused || ctxinfo->xfail_refused.load(std::memory_order_relaxed);
    if (ctxinfo->xfail_requested) {
        failure.xfail_requested = true;
        if (!ctxinfo->xfail_reason.empty()) {
            failure.xfail_reason = ctxinfo->xfail_reason;
        }
    }
}

// A phase result names one failure. Keeps the others that the phase recorded, with their locations.
// The caller holds the context's lock.
inline void append_other_failures(const gentest::detail::TestContextInfo &ctxinfo, std::string_view reported,
                                  MeasurementCaseFailure &failure) {
    for (std::size_t i = 0; i < ctxinfo.failures.size(); ++i) {
        if (ctxinfo.failures[i] == reported) {
            continue;
        }
        MeasuredFailureDetail detail{.message = ctxinfo.failures[i]};
        if (i < ctxinfo.failure_locations.size()) {
            detail.file = ctxinfo.failure_locations[i].file;
            detail.line = ctxinfo.failure_locations[i].line;
        }
        failure.other_failures.push_back(std::move(detail));
    }
}

inline void finalize_call_phase_failure(const std::shared_ptr<gentest::detail::TestContextInfo> &ctxinfo,
                                        std::string_view default_skip_reason, const std::string &assertion_fallback, bool &had_assert_fail,
                                        MeasurementCaseFailure &failure) {
    capture_first_failure_location(ctxinfo, failure);
    capture_measured_logs(ctxinfo, failure);
    capture_outcome_requests(ctxinfo, failure);

    // The call scope flushes deferred mock failures before we choose the diagnostic.
    std::scoped_lock lk(ctxinfo->mtx);
    if (!ctxinfo->failures.empty()) {
        gentest::detail::record_bench_error(ctxinfo->failures.front());
        // An exception that ended the call was recorded first and stays the reported error.
        if (const auto &reported = gentest::detail::pending_bench_error_storage()) {
            append_other_failures(*ctxinfo, *reported, failure);
        }
    } else if (ctxinfo->runtime_skip_requested.load(std::memory_order_relaxed)) {
        gentest::detail::record_bench_error(ctxinfo->runtime_skip_reason.empty() ? std::string(default_skip_reason)
                                                                                 : ctxinfo->runtime_skip_reason);
    } else if (had_assert_fail || ctxinfo->has_failures.load(std::memory_order_relaxed)) {
        gentest::detail::record_bench_error(assertion_fallback);
    } else {
        return;
    }
    had_assert_fail = true;
}

template <typename Clock     = std::chrono::steady_clock, typename BodyFn, typename InterruptedFn,
          typename OnWaiting = gentest::detail::IgnoreAdoptedContextWait>
double run_call_phase_with_context(const gentest::Case &c, std::string_view default_skip_reason, BodyFn &&body,
                                   InterruptedFn &&on_interrupted, bool &had_assert_fail, MeasurementCaseFailure &failure,
                                   OnWaiting on_waiting = {}) {
    using clock     = Clock;
    auto ctxinfo    = gentest::runner::detail::make_active_test_context(c.name);
    had_assert_fail = false;
    ctxinfo->buffer_stdout_log.store(true, std::memory_order_release);
    std::string assertion_fallback;
    auto        start      = typename clock::time_point{};
    auto        end        = typename clock::time_point{};
    bool        stopped    = false;
    const auto  stop_timer = [&] {
        if (stopped) {
            return;
        }
        end     = clock::now();
        stopped = true;
    };
    {
        gentest::runner::detail::BasicCurrentTestScope<OnWaiting> test_scope(ctxinfo, std::move(on_waiting));
        gentest::detail::BenchPhaseScope                          bench_scope(gentest::detail::BenchPhase::Call);
        bool                                                      caught_skip = false;
        try {
            // Bench/jitter per-call timing should measure only the user call body.
            start = clock::now();
            body(ctxinfo->has_failures);
            stop_timer();
        } catch (const gentest::detail::skip_exception &) {
            stop_timer();
            on_interrupted();
            caught_skip        = true;
            assertion_fallback = default_skip_reason;
            had_assert_fail    = true;
        } catch (const gentest::assertion &e) {
            stop_timer();
            on_interrupted();
            assertion_fallback = e.message();
            had_assert_fail    = true;
        } catch (const gentest::failure &e) {
            stop_timer();
            on_interrupted();
            gentest::detail::record_bench_error(e.what());
            had_assert_fail = true;
        } catch (const std::exception &e) {
            stop_timer();
            on_interrupted();
            gentest::detail::record_bench_error(fmt::format("std::exception: {}", e.what()));
            had_assert_fail = true;
        } catch (...) {
            stop_timer();
            on_interrupted();
            gentest::detail::record_bench_error("unknown exception");
            had_assert_fail = true;
        }

        if (!caught_skip)
            gentest::detail::report_pending_mock_failures(*ctxinfo);
    }
    finalize_call_phase_failure(ctxinfo, default_skip_reason, assertion_fallback, had_assert_fail, failure);
    return std::chrono::duration<double>(end - start).count();
}

} // namespace gentest::runner::detail
