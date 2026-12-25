#pragma once

#include "gentest/runner.h"
#include "runner_case_invoker.h"

#include <chrono>
#include <cstddef>
#include <exception>
#include <memory>
#include <string>
#include <vector>

namespace gentest::runner {

enum class ManualBodyState { Inactive, Pending, Active };

struct AsyncCaseRun {
    std::size_t                                       case_index  = 0;
    void                                             *fixture_ctx = nullptr;
    std::shared_ptr<gentest::detail::TestContextInfo> ctxinfo;
    gentest::detail::AsyncTaskPtr                     task;
    std::chrono::steady_clock::time_point             start;
    std::chrono::steady_clock::time_point             end;
    InvokeException                                   exception = InvokeException::None;
    std::string                                       message;
    bool                                              ready_to_finalize = false;
    bool                                              finalized         = false;
    ManualBodyState                                   manual_body       = ManualBodyState::Inactive;
};

[[nodiscard]] bool async_run_needs_fail_fast_cleanup(AsyncCaseRun &run);
void               classify_async_exception(AsyncCaseRun &run);
void               classify_async_exception(AsyncCaseRun &run, const std::exception_ptr &ex);
auto               finish_async_run(AsyncCaseRun &run) -> InvokeResult;
void schedule_async_case(std::vector<AsyncCaseRun> &runs, const gentest::Case &test, std::size_t case_index, void *fixture_ctx);

} // namespace gentest::runner
