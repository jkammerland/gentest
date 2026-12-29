#include "runner_async_state.h"

#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/runtime_context.h"
#include "runner_context_scope.h"

#include <atomic>
#include <exception>
#include <fmt/format.h>
#include <mutex>
#include <utility>

namespace gentest::runner {

static void read_async_exception(AsyncCaseRun &run) {
    if (run.exception != InvokeException::None || !run.task) {
        return;
    }
    const auto ex = run.task->exception();
    if (!ex) {
        return;
    }

    gentest::runner::detail::CurrentTestContextScope current_scope(run.ctxinfo);
    try {
        std::rethrow_exception(ex);
    } catch (const gentest::detail::blocked_exception &e) {
        run.exception = InvokeException::Blocked;
        run.message   = e.reason();
    } catch (const gentest::detail::skip_exception &) { run.exception = InvokeException::Skip; } catch (const gentest::assertion &e) {
        run.exception = InvokeException::Assertion;
        run.message   = e.message();
    } catch (const gentest::failure &e) {
        run.exception = InvokeException::Failure;
        gentest::detail::record_failure(fmt::format("FAIL() :: {}", e.what()));
        run.message = e.what();
    } catch (const std::exception &e) {
        run.exception = InvokeException::StdException;
        gentest::detail::record_failure(fmt::format("unexpected std::exception: {}", e.what()));
        run.message = fmt::format("std::exception: {}", e.what());
    } catch (...) {
        run.exception = InvokeException::Unknown;
        gentest::detail::record_failure("unknown exception");
        run.message = "unknown exception";
    }
}

void classify_async_exception(AsyncCaseRun &run) {
    read_async_exception(run);

    if (run.exception != InvokeException::Skip && !run.ctxinfo->pending_mock_failures.empty()) {
        gentest::runner::detail::CurrentTestContextScope current_scope(run.ctxinfo);
        gentest::detail::report_pending_mock_failures(*run.ctxinfo);
    }
}

bool async_run_needs_fail_fast_cleanup(AsyncCaseRun &run) {
    classify_async_exception(run);
    if (run.exception == InvokeException::Blocked) {
        return true;
    }

    const bool failed = run.ctxinfo->has_failures.load(std::memory_order_acquire);
    if (run.exception == InvokeException::Skip) {
        return failed;
    }

    // An expected failure with a successful body may become an XPASS.
    // Cleanup can still change its outcome before the executor checks the counters.
    std::lock_guard<std::mutex> lk(run.ctxinfo->mtx);
    const bool                  xfail = run.ctxinfo->xfail_requested && !run.ctxinfo->xfail_refused.load(std::memory_order_relaxed);
    return xfail != (failed || run.exception != InvokeException::None);
}

auto finish_async_run(AsyncCaseRun &run) -> InvokeResult {
    classify_async_exception(run);

    // Coroutine parameters and canceled local fixtures can survive final_suspend.
    // Retire the frame under its owner before closing the notification subject.
    gentest::runner::detail::request_active_test_context_stop(run.ctxinfo);
    gentest::detail::wait_for_adopted_contexts(run.ctxinfo);
    {
        gentest::runner::detail::CurrentTestContextScope current_scope(run.ctxinfo);
        run.task.reset();
    }
    gentest::runner::detail::finish_active_test_context(run.ctxinfo);
    gentest::detail::flush_current_buffer_for(run.ctxinfo.get());
    run.end = std::chrono::steady_clock::now();
    InvokeResult inv;
    inv.ctxinfo   = run.ctxinfo;
    inv.exception = run.exception;
    inv.message   = std::move(run.message);
    inv.elapsed_s = std::chrono::duration<double>(run.end - run.start).count();
    return inv;
}

void schedule_async_case(std::vector<AsyncCaseRun> &runs, const gentest::Case &test, std::size_t case_index, void *fixture_ctx) {
    AsyncCaseRun run;
    run.case_index  = case_index;
    run.fixture_ctx = fixture_ctx;
    run.manual_body = test.reports_body_start ? ManualBodyState::Inactive : ManualBodyState::Pending;
    run.ctxinfo     = gentest::runner::detail::make_active_test_context(test.name);
    gentest::detail::start_framework_case(*run.ctxinfo, test.name);
    run.ctxinfo->recording = gentest::detail::make_case_recording(test);
    run.start              = std::chrono::steady_clock::now();

    {
        gentest::runner::detail::CurrentTestContextScope current_scope(run.ctxinfo);
        try {
            if (test.async_fn) {
                // Generated coroutine adapters signal body entry after awaited setup.
                // The scheduler marks a manually registered coroutine on its first resume.
                run.task = test.async_fn(fixture_ctx);
            }
            if (!run.task) {
                run.exception = InvokeException::Failure;
                run.message   = "async test did not create a coroutine task";
                gentest::detail::record_failure(run.message);
            }
        } catch (const gentest::detail::skip_exception &) { run.exception = InvokeException::Skip; } catch (const gentest::assertion &e) {
            run.exception = InvokeException::Assertion;
            run.message   = e.message();
        } catch (const gentest::failure &e) {
            run.exception = InvokeException::Failure;
            gentest::detail::record_failure(fmt::format("FAIL() :: {}", e.what()));
            run.message = e.what();
        } catch (const std::exception &e) {
            run.exception = InvokeException::StdException;
            gentest::detail::record_failure(fmt::format("unexpected std::exception: {}", e.what()));
            run.message = fmt::format("std::exception: {}", e.what());
        } catch (...) {
            run.exception = InvokeException::Unknown;
            gentest::detail::record_failure("unknown exception");
            run.message = "unknown exception";
        }
    }

    runs.push_back(std::move(run));
}

} // namespace gentest::runner
