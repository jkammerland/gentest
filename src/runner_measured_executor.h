#pragma once

#include "gentest/detail/bench_stats.h"
#include "gentest/runner.h"
#include "runner_cli.h"

#include <cstddef>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::runner {

struct BenchResult {
    std::size_t         epochs             = 0;
    std::size_t         iters_per_epoch    = 0;
    std::size_t         total_iters        = 0;
    double              best_ns            = 0;
    double              worst_ns           = 0;
    double              median_ns          = 0;
    double              mean_ns            = 0;
    double              p05_ns             = 0;
    double              p95_ns             = 0;
    double              p99_ns             = 0;
    double              total_time_s       = 0;
    double              warmup_time_s      = 0;
    double              wall_time_s        = 0;
    double              calibration_time_s = 0;
    std::size_t         calibration_iters  = 0;
    MeasurementSnapshot measurement;
    std::uint64_t       effective_items_per_call  = 0;
    double              measured_call_wall_time_s = 0;
    double              stddev_ns                 = 0;

    std::vector<std::string> logs; // Only available through the per-case success callback.
};

struct JitterResult {
    std::size_t                epochs             = 0;
    std::size_t                iters_per_epoch    = 0;
    std::size_t                total_iters        = 0;
    bool                       batch_mode         = false;
    std::size_t                calls_per_sample   = 1;
    double                     min_ns             = 0;
    double                     max_ns             = 0;
    double                     median_ns          = 0;
    double                     mean_ns            = 0;
    double                     stddev_ns          = 0;
    double                     p05_ns             = 0;
    double                     p95_ns             = 0;
    double                     p99_ns             = 0;
    double                     overhead_mean_ns   = 0;
    double                     overhead_sd_ns     = 0;
    double                     overhead_ratio_pct = 0;
    double                     total_time_s       = 0;
    double                     warmup_time_s      = 0;
    double                     wall_time_s        = 0;
    double                     calibration_time_s = 0;
    std::size_t                calibration_iters  = 0;
    int                        histogram_bins     = 0;
    gentest::detail::Histogram histogram;
    std::size_t                sample_count = 0;
    std::vector<double>        samples_ns; // Only available through the per-case success callback.
    MeasurementSnapshot        measurement;
    std::vector<std::string>   logs; // Only available through the per-case success callback.
};

struct BenchReportRow {
    const gentest::Case *c = nullptr;
    BenchResult          result{};
};

struct JitterReportRow {
    const gentest::Case *c = nullptr;
    JitterResult         result{};
};

struct TimedRunStatus {
    bool        ok      = true;
    bool        stopped = false;
    std::size_t total   = 0;
    std::size_t passed  = 0;
    std::size_t skipped = 0;
    std::size_t blocked = 0;
    std::size_t failed  = 0; // Includes xpass.
    std::size_t xfail   = 0; // Also counted in skipped.
    std::size_t xpass   = 0;
};

struct MeasuredFailureDetail {
    std::string message;
    std::string file;
    unsigned    line = 0;
};

struct MeasurementCaseFailure {
    std::string              reason;
    std::string              source_file;
    std::vector<std::string> logs;
    unsigned                 source_line        = 0;
    bool                     allocation_failure = false;
    bool                     skipped            = false;
    bool                     infra_failure      = false;
    double                   time_s             = 0.0;
    std::string_view         phase{};

    // Failures recorded besides the one in `reason`.
    std::vector<MeasuredFailureDetail> other_failures;

    // Requests from any phase, and the outcome they lead to once the case has finished.
    bool        capture_logs    = false;
    bool        skip_requested  = false;
    bool        xfail_requested = false;
    bool        xfail_refused   = false; // A phase had a failure that xfail() must not cover.
    bool        xfail           = false;
    bool        xpass           = false;
    std::string xfail_reason;
};

// The failure text of a case that was expected to fail but passed.
std::string xpass_message(const MeasurementCaseFailure &failure);

using MeasurementFailureFn = std::function<void(const gentest::Case &, const MeasurementCaseFailure &, std::string_view)>;
using BenchSuccessFn       = std::function<void(const gentest::Case &, const BenchResult &)>;
using JitterSuccessFn      = std::function<void(const gentest::Case &, const JitterResult &)>;

TimedRunStatus run_selected_benches(std::span<const gentest::Case> cases, std::span<const std::size_t> idxs, const CliOptions &opt,
                                    bool fail_fast, const BenchSuccessFn &on_success, const MeasurementFailureFn &on_failure,
                                    std::vector<BenchReportRow> *report_rows = nullptr);

TimedRunStatus run_selected_jitters(std::span<const gentest::Case> cases, std::span<const std::size_t> idxs, const CliOptions &opt,
                                    bool fail_fast, const JitterSuccessFn &on_success, const MeasurementFailureFn &on_failure,
                                    std::vector<JitterReportRow> *report_rows = nullptr);

} // namespace gentest::runner
