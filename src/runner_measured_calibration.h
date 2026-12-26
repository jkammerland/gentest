#pragma once

#include "gentest/detail/bench_stats.h"
#include "runner_cli.h"
#include "runner_measured_format.h"

#include <chrono>
#include <cstddef>
#include <vector>

namespace gentest::runner::detail {

struct OverheadEstimate {
    double      mean_ns   = 0.0;
    double      stddev_ns = 0.0;
    std::size_t samples   = 0;
};

// The last epoch has `completed` calls and took `elapsed_s`. The warmup fields describe
// the check epoch when it also counts as the first warmup epoch.
struct CalibratedEpoch {
    std::size_t iterations       = 1;
    std::size_t completed        = 0;
    double      elapsed_s        = 0.0;
    bool        had_assert       = false;
    std::size_t total_calls      = 0;
    double      total_elapsed_s  = 0;
    std::size_t warmup_epochs    = 0;
    double      warmup_elapsed_s = 0;
};

// Doubles the calls per epoch until an epoch lasts at least the minimum. A slow first call, such as a
// lazy initialization, can reach the minimum alone, so another epoch with the same count checks the result.
// `run_epoch(iterations, completed, had_assert)` returns the seconds that one epoch took.
template <typename RunEpoch>
CalibratedEpoch calibrate_epoch_iterations(const BenchConfig &cfg, std::size_t warmup_epochs, const RunEpoch &run_epoch) {
    CalibratedEpoch calibration{};

    const auto run   = [&] { calibration.elapsed_s = run_epoch(calibration.iterations, calibration.completed, calibration.had_assert); };
    const auto count = [&] {
        calibration.total_calls += calibration.completed;
        calibration.total_elapsed_s += calibration.elapsed_s;
    };

    while (true) {
        run();
        count();
        // Look at the cap before doubling: the returned count must be one that was executed
        // and timed, never the next untried doubling.
        const bool at_cap = calibration.iterations > cfg.max_calibration_iterations / 2;
        if (calibration.had_assert || at_cap || cfg.min_epoch_time_s <= 0.0) {
            return calibration;
        }

        if (calibration.elapsed_s >= cfg.min_epoch_time_s) {
            run();
            // Epochs vary, so only a clearly shorter one rejects the count.
            const bool accepted = !calibration.had_assert && calibration.elapsed_s >= cfg.min_epoch_time_s / 2;
            if (accepted && warmup_epochs != 0) {
                calibration.warmup_epochs    = 1;
                calibration.warmup_elapsed_s = calibration.elapsed_s;
                return calibration;
            }
            count();
            if (accepted || calibration.had_assert) {
                return calibration;
            }
        }
        calibration.iterations *= 2;
    }
}

// The cost of one clock read, which is also the time that a sample contains besides the call: it starts
// inside the first read and ends inside the second.
template <typename Clock = std::chrono::steady_clock> OverheadEstimate estimate_clock_read(std::size_t sample_count) {
    OverheadEstimate est{};
    if (sample_count == 0)
        return est;
    constexpr std::size_t repeat = 256;
    std::vector<double>   samples;
    samples.reserve(sample_count);
    for (std::size_t i = 0; i < sample_count; ++i) {
        auto start = Clock::now();
        // The final read completes the last interval.
        for (std::size_t r = 1; r < repeat; ++r) {
            (void)Clock::now();
        }
        auto         end = Clock::now();
        const double ns  = ns_from_s(std::chrono::duration<double>(end - start).count()) / static_cast<double>(repeat);
        samples.push_back(ns);
    }
    const auto stats = gentest::detail::compute_sample_stats(samples);
    est.mean_ns      = stats.mean;
    est.stddev_ns    = stats.stddev;
    est.samples      = stats.count;
    return est;
}

} // namespace gentest::runner::detail
