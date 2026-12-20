#include "runner_measured_format.h"
#include "runner_measured_report_data.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fmt/format.h>
#include <initializer_list>
#include <map>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

namespace gentest::runner::measured {

bool jitter_averages_calls(const JitterResult &result) { return result.batch_mode && result.calls_per_sample > 1; }

std::string_view jitter_mode(const JitterResult &result) { return result.batch_mode ? "batch" : "per-call"; }

std::string_view jitter_sample_kind(const JitterResult &result) { return jitter_averages_calls(result) ? "batch-average" : "per-call"; }

std::string jitter_sampling_warning(const gentest::Case &c, const JitterResult &result) {
    // A batch of one call does not average away individual-call latency spikes.
    if (!jitter_averages_calls(result)) {
        return {};
    }
    return fmt::format("{}: batch sampling active ({} calls/sample). Histogram, percentiles, standard deviation and maximum describe "
                       "batch averages; individual-call latency spikes may be hidden.",
                       c.name, result.calls_per_sample);
}

std::uint64_t case_items_per_call(const gentest::Case &c) { return c.items_per_call == 0 ? 1 : c.items_per_call; }

std::uint64_t result_items_per_call(const gentest::Case &c, const BenchResult &result) {
    // Runtime item counts replace the annotation; zero preserves manually constructed legacy results.
    return result.effective_items_per_call == 0 ? case_items_per_call(c) : result.effective_items_per_call;
}

std::uint64_t result_items_per_call(const gentest::Case &c, const JitterResult &) { return case_items_per_call(c); }

std::string_view execution_mode(const PrimaryMeasurement &primary) {
    return primary.execution == BenchmarkExecution::Once ? "once" : "calibrated";
}

std::string_view time_source(const PrimaryMeasurement &primary) {
    return primary.time_source == BenchmarkTimeSource::Supplied ? "supplied" : "runner";
}

std::string_view sampling_kind(const BenchResult &result) {
    switch (result.measurement.primary.sampling) {
    case MeasurementSampling::EpochAverage: return "epoch-average";
    case MeasurementSampling::PerCall: return "per-call";
    case MeasurementSampling::BatchAverage: return "batch-average";
    case MeasurementSampling::SingleCall: return "single-call";
    }
    return "epoch-average";
}

std::string_view sampling_kind(const JitterResult &result) { return jitter_sample_kind(result); }

double measured_call_wall_time(const BenchResult &result) { return result.measured_call_wall_time_s; }

double measured_call_wall_time(const JitterResult &result) { return result.measurement.primary.measured_wall_seconds; }

double total_items(const BenchResult &result, const gentest::Case &c) {
    return static_cast<double>(result.total_iters) * static_cast<double>(result_items_per_call(c, result));
}

double total_items(const JitterResult &result, const gentest::Case &c) {
    return static_cast<double>(result.total_iters) * static_cast<double>(case_items_per_call(c));
}

const gentest::detail::Histogram &select_jitter_histogram(const JitterResult &result, int bins,
                                                          gentest::detail::Histogram &fallback_histogram) {
    if (result.histogram_bins == bins) {
        return result.histogram;
    }
    fallback_histogram = gentest::detail::compute_histogram(result.samples_ns, bins);
    return fallback_histogram;
}

namespace {

std::size_t baseline_batch_width(const BenchResult &) { return 0; }

std::size_t baseline_batch_width(const JitterResult &result) { return jitter_averages_calls(result) ? result.calls_per_sample : 0; }

using BaselineKey = std::tuple<std::string, BenchmarkExecution, BenchmarkTimeSource, std::string_view, std::size_t>;

template <typename Result> BaselineKey baseline_key(const gentest::Case &c, const Result &result) {
    // Timing sources and averaging widths change the measured population, so suite identity alone is insufficient.
    const auto &primary = result.measurement.primary;
    return {std::string(c.suite), primary.execution, primary.time_source, sampling_kind(result), baseline_batch_width(result)};
}

std::string format_machine_number(double value) {
    if (!std::isfinite(value)) {
        return {};
    }
    return fmt::format("{:.17g}", value);
}

MachineField machine_string(std::string key, std::string value) {
    return MachineField{.key = std::move(key), .value = std::move(value), .kind = MachineValueKind::String};
}

MachineField machine_string(std::string key, std::string_view value) { return machine_string(std::move(key), std::string(value)); }

MachineField machine_number(std::string key, double value) {
    std::string text = format_machine_number(value);
    if (text.empty()) {
        return MachineField{.key = std::move(key), .kind = MachineValueKind::Null};
    }
    return MachineField{.key = std::move(key), .value = std::move(text), .kind = MachineValueKind::Number};
}

template <typename Int> MachineField machine_count(std::string key, Int value) {
    return MachineField{.key   = std::move(key),
                        .value = fmt::format("{}", static_cast<std::uint64_t>(value)),
                        .kind  = MachineValueKind::Number};
}

MachineField machine_bool(std::string key, bool value) {
    return MachineField{.key = std::move(key), .value = value ? "true" : "false", .kind = MachineValueKind::Bool};
}

MachineField machine_null(std::string key) { return MachineField{.key = std::move(key), .kind = MachineValueKind::Null}; }

MachineField machine_optional_pct(std::string key, bool present, double value) {
    return present ? machine_number(std::move(key), value) : machine_null(std::move(key));
}

MachineRow machine_row(std::initializer_list<MachineField> fields) { return MachineRow{.fields = std::vector<MachineField>(fields)}; }

std::string time_header(std::string_view label, std::string_view denominator, TimeUnitMode mode) {
    if (mode == TimeUnitMode::Ns) {
        return fmt::format("{} (ns/{})", label, denominator);
    }
    return fmt::format("{}/{}", label, denominator);
}

std::string time_header_s(std::string_view label, TimeUnitMode mode) {
    if (mode == TimeUnitMode::Ns) {
        return fmt::format("{} (ns)", label);
    }
    return std::string(label);
}

std::string format_report_time_ns(double value_ns, TimeUnitMode mode) {
    const TimeDisplaySpec spec = pick_time_display_spec_from_ns(std::fabs(value_ns), mode);
    std::string           text = format_scaled_time_ns(value_ns, spec);
    if (mode == TimeUnitMode::Auto) {
        text += ' ';
        text += spec.suffix;
    }
    return text;
}

std::string format_report_time_s(double value_s, TimeUnitMode mode) { return format_report_time_ns(ns_from_s(value_s), mode); }

std::vector<gentest::detail::HistogramBin> per_item_histogram_bins(std::span<const gentest::detail::HistogramBin> bins,
                                                                   std::uint64_t                                  items_per_call) {
    std::vector<gentest::detail::HistogramBin> scaled;
    scaled.reserve(bins.size());
    const auto divisor = static_cast<double>(items_per_call == 0 ? 1 : items_per_call);
    for (const auto &bin : bins) {
        scaled.push_back(gentest::detail::HistogramBin{
            .lo                 = bin.lo / divisor,
            .hi                 = bin.hi / divisor,
            .count              = bin.count,
            .percent            = bin.percent,
            .cumulative_percent = bin.cumulative_percent,
            .inclusive_hi       = bin.inclusive_hi,
        });
    }
    return scaled;
}

} // namespace

ReportTable make_measurements_table(std::string_view kind, TimeUnitMode mode) {
    return ReportTable{
        .title       = kind == "bench" ? "Benchmark measurements" : "Jitter measurements",
        .id          = fmt::format("{}.measurements", kind),
        .report      = std::string(kind),
        .headers     = {"Benchmark", "Suite", "Series", "Count", time_header_s("Min", mode), time_header_s("Max", mode),
                        time_header_s("Mean", mode), time_header_s("Median", mode), time_header_s("StdDev (population)", mode),
                        time_header_s("P05", mode), time_header_s("P95", mode), time_header_s("P99", mode)},
        .right_align = {false, false, false, true, true, true, true, true, true, true, true, true},
    };
}

void append_measurements(ReportTable &table, const gentest::Case &c, const MeasurementSnapshot &snapshot, TimeUnitMode mode) {
    constexpr std::array<std::pair<std::string_view, double DurationSummary::*>, 8> statistics{{
        {"min_ns", &DurationSummary::min_ns},
        {"max_ns", &DurationSummary::max_ns},
        {"mean_ns", &DurationSummary::mean_ns},
        {"median_ns", &DurationSummary::median_ns},
        {"stddev_ns", &DurationSummary::stddev_ns},
        {"p05_ns", &DurationSummary::p05_ns},
        {"p95_ns", &DurationSummary::p95_ns},
        {"p99_ns", &DurationSummary::p99_ns},
    }};

    // Each series contains independent observations. Overlap is valid, so do not sum or normalize them.
    for (const auto &timing : snapshot.timings) {
        std::vector<std::string> cells{std::string(c.name), std::string(c.suite), timing.name, fmt::format("{}", timing.statistics.count)};
        auto        machine  = machine_row({machine_string("benchmark", c.name), machine_string("suite", c.suite),
                                            machine_string("series", timing.name), machine_count("count", timing.statistics.count),
                                            machine_string("execution_mode", execution_mode(snapshot.primary)),
                                            machine_string("time_source", time_source(snapshot.primary)),
                                            machine_string("sampling_kind", std::string_view("observation"))});
        const auto *duration = timing.statistics.count != 0 && timing.statistics.duration ? &*timing.statistics.duration : nullptr;
        for (const auto &[name, member] : statistics) {
            cells.push_back(duration ? format_report_time_ns(duration->*member, mode) : "-");
            machine.fields.push_back(duration ? machine_number(std::string(name), duration->*member) : machine_null(std::string(name)));
        }
        table.rows.push_back(std::move(cells));
        table.machine_rows.push_back(std::move(machine));
    }
}

std::vector<ReportTable> build_bench_report_tables(std::span<const BenchReportRow> rows, const CliOptions &opt) {
    std::map<BaselineKey, double> baseline_ns;
    for (const auto &row : rows) {
        if (!row.c || !row.c->is_baseline)
            continue;
        const auto key = baseline_key(*row.c, row.result);
        if (baseline_ns.find(key) == baseline_ns.end()) {
            baseline_ns.emplace(key, per_item_ns(row.result.median_ns, *row.c, row.result));
        }
    }

    const auto bench_calls_per_sec = [](const BenchResult &result) -> double {
        if (result.total_time_s <= 0.0 || result.total_iters == 0)
            return 0.0;
        return static_cast<double>(result.total_iters) / result.total_time_s;
    };

    ReportTable summary{
        .title  = "Benchmarks",
        .id     = "bench.summary",
        .report = "bench",
        .headers =
            {
                "Benchmark",
                "Samples",
                "Iters/epoch",
                "Items/call",
                time_header("Median", "item", opt.time_unit_mode),
                time_header("Mean", "item", opt.time_unit_mode),
                time_header("P05", "item", opt.time_unit_mode),
                time_header("P95", "item", opt.time_unit_mode),
                time_header("Worst", "item", opt.time_unit_mode),
                time_header_s("Total", opt.time_unit_mode),
                "Baseline Δ%",
                "Execution",
                "Time source",
                "Sampling",
            },
        .right_align = {false, true, true, true, true, true, true, true, true, true, true, false, false, false},
    };

    for (const auto &row : rows) {
        if (!row.c)
            continue;
        const auto        base_it            = baseline_ns.find(baseline_key(*row.c, row.result));
        const double      base_ns            = (base_it == baseline_ns.end()) ? 0.0 : base_it->second;
        const double      median_item_ns     = per_item_ns(row.result.median_ns, *row.c, row.result);
        const bool        has_baseline       = base_ns > 0.0;
        const double      baseline_delta_pct = has_baseline ? ((median_item_ns - base_ns) / base_ns * 100.0) : 0.0;
        const std::string baseline_cell      = has_baseline ? fmt::format("{:+.2f}%", baseline_delta_pct) : std::string("-");
        summary.rows.push_back({
            std::string(row.c->name),
            fmt::format("{}", row.result.epochs),
            fmt::format("{}", row.result.iters_per_epoch),
            fmt::format("{}", result_items_per_call(*row.c, row.result)),
            format_report_time_ns(median_item_ns, opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.mean_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.p05_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.p95_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.worst_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_s(row.result.wall_time_s, opt.time_unit_mode),
            baseline_cell,
            std::string(execution_mode(row.result.measurement.primary)),
            std::string(time_source(row.result.measurement.primary)),
            std::string(sampling_kind(row.result)),
        });
        summary.machine_rows.push_back(machine_row({
            machine_string("benchmark", row.c->name),
            machine_string("suite", row.c->suite),
            machine_bool("is_baseline", row.c->is_baseline),
            machine_string("execution_mode", execution_mode(row.result.measurement.primary)),
            machine_string("time_source", time_source(row.result.measurement.primary)),
            machine_string("sampling_kind", sampling_kind(row.result)),
            machine_count("samples", row.result.epochs),
            machine_count("iters_per_epoch", row.result.iters_per_epoch),
            machine_count("items_per_call", result_items_per_call(*row.c, row.result)),
            machine_number("median_ns_per_item", median_item_ns),
            machine_number("mean_ns_per_item", per_item_ns(row.result.mean_ns, *row.c, row.result)),
            machine_number("p05_ns_per_item", per_item_ns(row.result.p05_ns, *row.c, row.result)),
            machine_number("p95_ns_per_item", per_item_ns(row.result.p95_ns, *row.c, row.result)),
            machine_number("worst_ns_per_item", per_item_ns(row.result.worst_ns, *row.c, row.result)),
            machine_number("wall_time_s", row.result.wall_time_s),
            machine_number("measured_call_wall_time_s", measured_call_wall_time(row.result)),
            machine_optional_pct("baseline_delta_pct", has_baseline, baseline_delta_pct),
        }));
    }

    ReportTable debug{
        .title  = "Bench debug",
        .id     = "bench.debug",
        .report = "bench",
        .headers =
            {
                "Benchmark",
                "Epochs",
                "Iters/epoch",
                "Items/call",
                "Total calls",
                "Total items",
                time_header_s("Measured", opt.time_unit_mode),
                time_header_s("Wall", opt.time_unit_mode),
                time_header_s("Warmup", opt.time_unit_mode),
                "Calib iters",
                time_header_s("Calib", opt.time_unit_mode),
                time_header_s("Min epoch", opt.time_unit_mode),
                time_header_s("Min total", opt.time_unit_mode),
                time_header_s("Max total", opt.time_unit_mode),
                "Calls/sec",
                "Items/sec",
                time_header_s("Measured call wall", opt.time_unit_mode),
            },
        .right_align = {false, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true, true},
    };

    for (const auto &row : rows) {
        if (!row.c)
            continue;
        const double calls_per_sec = bench_calls_per_sec(row.result);
        const double items_per_sec = calls_per_sec * static_cast<double>(result_items_per_call(*row.c, row.result));
        debug.rows.push_back({
            std::string(row.c->name),
            fmt::format("{}", row.result.epochs),
            fmt::format("{}", row.result.iters_per_epoch),
            fmt::format("{}", result_items_per_call(*row.c, row.result)),
            fmt::format("{}", row.result.total_iters),
            fmt::format("{:.0f}", total_items(row.result, *row.c)),
            format_report_time_s(row.result.total_time_s, opt.time_unit_mode),
            format_report_time_s(row.result.wall_time_s, opt.time_unit_mode),
            format_report_time_s(row.result.warmup_time_s, opt.time_unit_mode),
            fmt::format("{}", row.result.calibration_iters),
            format_report_time_s(row.result.calibration_time_s, opt.time_unit_mode),
            format_report_time_s(opt.bench_cfg.min_epoch_time_s, opt.time_unit_mode),
            format_report_time_s(opt.bench_cfg.min_total_time_s, opt.time_unit_mode),
            format_report_time_s(opt.bench_cfg.max_total_time_s, opt.time_unit_mode),
            fmt::format("{:.3f}", calls_per_sec),
            fmt::format("{:.3f}", items_per_sec),
            format_report_time_s(measured_call_wall_time(row.result), opt.time_unit_mode),
        });
        debug.machine_rows.push_back(machine_row({
            machine_string("benchmark", row.c->name),
            machine_string("suite", row.c->suite),
            machine_count("epochs", row.result.epochs),
            machine_count("iters_per_epoch", row.result.iters_per_epoch),
            machine_count("items_per_call", result_items_per_call(*row.c, row.result)),
            machine_count("total_calls", row.result.total_iters),
            machine_number("total_items", total_items(row.result, *row.c)),
            machine_number("measured_time_s", row.result.total_time_s),
            machine_number("measured_call_wall_time_s", measured_call_wall_time(row.result)),
            machine_number("wall_time_s", row.result.wall_time_s),
            machine_number("warmup_time_s", row.result.warmup_time_s),
            machine_count("calibration_iters", row.result.calibration_iters),
            machine_number("calibration_time_s", row.result.calibration_time_s),
            machine_number("min_epoch_time_s", opt.bench_cfg.min_epoch_time_s),
            machine_number("min_total_time_s", opt.bench_cfg.min_total_time_s),
            machine_number("max_total_time_s", opt.bench_cfg.max_total_time_s),
            machine_number("calls_per_sec", calls_per_sec),
            machine_number("items_per_sec", items_per_sec),
        }));
    }

    std::vector<ReportTable> tables;
    tables.push_back(std::move(summary));
    tables.push_back(std::move(debug));
    auto measurements = make_measurements_table("bench", opt.time_unit_mode);
    for (const auto &row : rows) {
        if (row.c) {
            append_measurements(measurements, *row.c, row.result.measurement, opt.time_unit_mode);
        }
    }
    if (!measurements.rows.empty()) {
        tables.push_back(std::move(measurements));
    }
    return tables;
}

std::vector<ReportTable> build_jitter_report_tables(std::span<const JitterReportRow> rows, const CliOptions &opt) {
    bool                          has_batch_averages   = false;
    bool                          has_per_call_samples = false;
    std::map<BaselineKey, double> baseline_median_ns;
    std::map<BaselineKey, double> baseline_stddev_ns;
    for (const auto &row : rows) {
        if (!row.c)
            continue;
        if (jitter_averages_calls(row.result)) {
            has_batch_averages = true;
        } else {
            has_per_call_samples = true;
        }
        if (!row.c->is_baseline)
            continue;
        const auto key = baseline_key(*row.c, row.result);
        if (baseline_median_ns.find(key) == baseline_median_ns.end()) {
            baseline_median_ns.emplace(key, per_item_ns(row.result.median_ns, *row.c, row.result));
            baseline_stddev_ns.emplace(key, per_item_ns(row.result.stddev_ns, *row.c, row.result));
        }
    }

    const std::string_view   max_label = has_batch_averages ? (has_per_call_samples ? "Max sample" : "Max batch avg") : "Max";
    std::vector<ReportTable> tables;
    ReportTable              summary{
        .title  = "Jitter summary",
        .id     = "jitter.summary",
        .report = "jitter",
        .headers =
            {
                "Benchmark",
                "Sampling",
                "Calls/sample",
                "Samples",
                "Items/call",
                time_header("Median", "item", opt.time_unit_mode),
                time_header("Mean", "item", opt.time_unit_mode),
                time_header("StdDev", "item", opt.time_unit_mode),
                time_header("P05", "item", opt.time_unit_mode),
                time_header("P95", "item", opt.time_unit_mode),
                time_header("Min", "item", opt.time_unit_mode),
                time_header(max_label, "item", opt.time_unit_mode),
                time_header_s("Total", opt.time_unit_mode),
                "Baseline Δ%",
                "Baseline SD Δ%",
                "Execution",
                "Time source",
            },
        .right_align = {false, false, true, true, true, true, true, true, true, true, true, true, true, true, true, false, false},
    };

    for (const auto &row : rows) {
        if (!row.c)
            continue;
        const auto        key                    = baseline_key(*row.c, row.result);
        const auto        base_med_it            = baseline_median_ns.find(key);
        const auto        base_sd_it             = baseline_stddev_ns.find(key);
        const double      base_median            = (base_med_it == baseline_median_ns.end()) ? 0.0 : base_med_it->second;
        const double      base_sd                = (base_sd_it == baseline_stddev_ns.end()) ? 0.0 : base_sd_it->second;
        const double      median_item_ns         = per_item_ns(row.result.median_ns, *row.c, row.result);
        const double      sd_item_ns             = per_item_ns(row.result.stddev_ns, *row.c, row.result);
        const bool        has_baseline_med       = base_median > 0.0;
        const bool        has_baseline_sd        = base_sd > 0.0;
        const double      baseline_med_delta_pct = has_baseline_med ? ((median_item_ns - base_median) / base_median * 100.0) : 0.0;
        const double      baseline_sd_delta_pct  = has_baseline_sd ? ((sd_item_ns - base_sd) / base_sd * 100.0) : 0.0;
        const std::string baseline_med_cell      = has_baseline_med ? fmt::format("{:+.2f}%", baseline_med_delta_pct) : std::string("-");
        const std::string baseline_sd_cell       = has_baseline_sd ? fmt::format("{:+.2f}%", baseline_sd_delta_pct) : std::string("-");
        const std::string warning                = jitter_sampling_warning(*row.c, row.result);
        if (!warning.empty()) {
            summary.warnings.push_back(warning);
        }
        summary.rows.push_back({
            std::string(row.c->name),
            std::string(jitter_sample_kind(row.result)),
            fmt::format("{}", row.result.calls_per_sample),
            fmt::format("{}", row.result.sample_count),
            fmt::format("{}", result_items_per_call(*row.c, row.result)),
            format_report_time_ns(median_item_ns, opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.mean_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(sd_item_ns, opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.p05_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.p95_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.min_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_ns(per_item_ns(row.result.max_ns, *row.c, row.result), opt.time_unit_mode),
            format_report_time_s(row.result.wall_time_s, opt.time_unit_mode),
            baseline_med_cell,
            baseline_sd_cell,
            std::string(execution_mode(row.result.measurement.primary)),
            std::string(time_source(row.result.measurement.primary)),
        });
        summary.machine_rows.push_back(machine_row({
            machine_string("benchmark", row.c->name),
            machine_string("suite", row.c->suite),
            machine_bool("is_baseline", row.c->is_baseline),
            machine_string("execution_mode", execution_mode(row.result.measurement.primary)),
            machine_string("time_source", time_source(row.result.measurement.primary)),
            machine_string("sampling_kind", sampling_kind(row.result)),
            machine_string("mode", jitter_mode(row.result)),
            machine_string("sample_kind", jitter_sample_kind(row.result)),
            machine_count("calls_per_sample", row.result.calls_per_sample),
            warning.empty() ? machine_null("sampling_warning") : machine_string("sampling_warning", warning),
            machine_count("samples", row.result.sample_count),
            machine_count("items_per_call", result_items_per_call(*row.c, row.result)),
            machine_number("median_ns_per_item", median_item_ns),
            machine_number("mean_ns_per_item", per_item_ns(row.result.mean_ns, *row.c, row.result)),
            machine_number("stddev_ns_per_item", sd_item_ns),
            machine_number("p05_ns_per_item", per_item_ns(row.result.p05_ns, *row.c, row.result)),
            machine_number("p95_ns_per_item", per_item_ns(row.result.p95_ns, *row.c, row.result)),
            machine_number("min_ns_per_item", per_item_ns(row.result.min_ns, *row.c, row.result)),
            machine_number("max_ns_per_item", per_item_ns(row.result.max_ns, *row.c, row.result)),
            machine_number("wall_time_s", row.result.wall_time_s),
            machine_number("measured_call_wall_time_s", measured_call_wall_time(row.result)),
            machine_optional_pct("baseline_delta_pct", has_baseline_med, baseline_med_delta_pct),
            machine_optional_pct("baseline_stddev_delta_pct", has_baseline_sd, baseline_sd_delta_pct),
        }));
    }
    tables.push_back(std::move(summary));

    ReportTable debug{
        .title  = "Jitter debug",
        .id     = "jitter.debug",
        .report = "jitter",
        .headers =
            {
                "Benchmark",
                "Mode",
                "Calls/sample",
                "Samples",
                "Iters/epoch",
                "Items/call",
                time_header("Overhead", "call", opt.time_unit_mode),
                "Overhead %",
                time_header_s("Measured", opt.time_unit_mode),
                time_header_s("Warmup", opt.time_unit_mode),
                time_header_s("Min total", opt.time_unit_mode),
                time_header_s("Max total", opt.time_unit_mode),
                time_header_s("Wall", opt.time_unit_mode),
            },
        .right_align = {false, false, true, true, true, true, true, true, true, true, true, true, true},
    };

    for (const auto &row : rows) {
        if (!row.c)
            continue;
        const std::string mode = std::string(jitter_mode(row.result));
        const std::string overhead_cell =
            (row.result.overhead_mean_ns > 0.0)
                ? fmt::format("{} +/- {}", format_report_time_ns(row.result.overhead_mean_ns, opt.time_unit_mode),
                              format_report_time_ns(row.result.overhead_sd_ns, opt.time_unit_mode))
                : std::string("-");
        const std::string overhead_pct =
            (row.result.overhead_ratio_pct > 0.0) ? fmt::format("{:.2f}%", row.result.overhead_ratio_pct) : std::string("-");
        debug.rows.push_back({
            std::string(row.c->name),
            mode,
            fmt::format("{}", row.result.calls_per_sample),
            fmt::format("{}", row.result.sample_count),
            fmt::format("{}", row.result.iters_per_epoch),
            fmt::format("{}", result_items_per_call(*row.c, row.result)),
            overhead_cell,
            overhead_pct,
            format_report_time_s(row.result.total_time_s, opt.time_unit_mode),
            format_report_time_s(row.result.warmup_time_s, opt.time_unit_mode),
            format_report_time_s(opt.bench_cfg.min_total_time_s, opt.time_unit_mode),
            format_report_time_s(opt.bench_cfg.max_total_time_s, opt.time_unit_mode),
            format_report_time_s(row.result.wall_time_s, opt.time_unit_mode),
        });
        debug.machine_rows.push_back(machine_row({
            machine_string("benchmark", row.c->name),
            machine_string("suite", row.c->suite),
            machine_string("mode", mode),
            machine_bool("batch_mode", row.result.batch_mode),
            machine_string("sample_kind", jitter_sample_kind(row.result)),
            machine_count("calls_per_sample", row.result.calls_per_sample),
            machine_count("samples", row.result.sample_count),
            machine_count("iters_per_epoch", row.result.iters_per_epoch),
            machine_count("items_per_call", result_items_per_call(*row.c, row.result)),
            machine_number("overhead_mean_ns_per_call", row.result.overhead_mean_ns),
            machine_number("overhead_sd_ns_per_call", row.result.overhead_sd_ns),
            machine_number("overhead_ratio_pct", row.result.overhead_ratio_pct),
            machine_number("measured_time_s", row.result.total_time_s),
            machine_number("measured_call_wall_time_s", measured_call_wall_time(row.result)),
            machine_number("warmup_time_s", row.result.warmup_time_s),
            machine_number("min_total_time_s", opt.bench_cfg.min_total_time_s),
            machine_number("max_total_time_s", opt.bench_cfg.max_total_time_s),
            machine_number("wall_time_s", row.result.wall_time_s),
        }));
    }
    tables.push_back(std::move(debug));

    auto measurements = make_measurements_table("jitter", opt.time_unit_mode);
    for (const auto &row : rows) {
        if (row.c) {
            append_measurements(measurements, *row.c, row.result.measurement, opt.time_unit_mode);
        }
    }
    if (!measurements.rows.empty()) {
        tables.push_back(std::move(measurements));
    }

    for (const auto &row : rows) {
        if (!row.c)
            continue;

        // Only a complete set of observations can be rebinned.
        const int bins = row.result.samples_ns.size() == row.result.sample_count ? opt.jitter_bins : row.result.histogram_bins;
        gentest::detail::Histogram fallback_histogram;
        const auto                &hist_data   = select_jitter_histogram(row.result, bins, fallback_histogram);
        const auto                 scaled_bins = per_item_histogram_bins(hist_data.bins, result_items_per_call(*row.c, row.result));

        double hist_abs_max_ns = 0.0;
        for (const auto &bin : scaled_bins) {
            hist_abs_max_ns = std::max({hist_abs_max_ns, std::fabs(bin.lo), std::fabs(bin.hi)});
        }
        TimeDisplaySpec                  hist_spec    = pick_time_display_spec_from_ns(hist_abs_max_ns, opt.time_unit_mode);
        std::vector<DisplayHistogramBin> display_bins = make_display_histogram_bins(scaled_bins, hist_spec);
        if (opt.time_unit_mode == TimeUnitMode::Auto) {
            while (has_duplicate_display_ranges(display_bins)) {
                TimeDisplaySpec finer_spec;
                if (!pick_finer_time_display_spec(hist_spec, finer_spec))
                    break;
                hist_spec    = finer_spec;
                display_bins = make_display_histogram_bins(scaled_bins, hist_spec);
            }
        }
        const std::size_t pre_merge_bins = display_bins.size();
        if (has_duplicate_display_ranges(display_bins)) {
            display_bins = merge_duplicate_display_ranges(display_bins);
        }
        if (display_bins.size() < pre_merge_bins) {
            fmt::print(stderr, "note: merged {} histogram bins due displayed {} range precision\n", pre_merge_bins - display_bins.size(),
                       hist_spec.suffix);
        }

        ReportTable hist{
            .title   = jitter_averages_calls(row.result) ? fmt::format("Jitter batch-average histogram (bins={}, name={}, calls/sample={})",
                                                                       bins, row.c->name, row.result.calls_per_sample)
                                                         : fmt::format("Jitter histogram (bins={}, name={})", bins, row.c->name),
            .id      = "jitter.histogram",
            .report  = "jitter",
            .headers = {"Bin", fmt::format("Range ({}/item)", hist_spec.suffix), "Count", "Percent", "Cumulative %"},
            .right_align = {true, false, true, true, true},
        };

        const auto  total_samples    = static_cast<double>(row.result.sample_count);
        std::size_t cumulative_count = 0;
        for (std::size_t i = 0; i < scaled_bins.size(); ++i) {
            const auto &bin = scaled_bins[i];
            cumulative_count += bin.count;
            const double pct            = (total_samples > 0.0) ? (static_cast<double>(bin.count) / total_samples * 100.0) : 0.0;
            const double cumulative_pct = (total_samples > 0.0) ? (static_cast<double>(cumulative_count) / total_samples * 100.0) : 0.0;
            hist.machine_rows.push_back(machine_row({
                machine_string("benchmark", row.c->name),
                machine_string("suite", row.c->suite),
                machine_string("mode", jitter_mode(row.result)),
                machine_string("sample_kind", jitter_sample_kind(row.result)),
                machine_count("calls_per_sample", row.result.calls_per_sample),
                machine_count("bin", i + 1),
                machine_number("range_lo_ns_per_item", bin.lo),
                machine_number("range_hi_ns_per_item", bin.hi),
                machine_bool("inclusive_hi", bin.inclusive_hi),
                machine_count("count", bin.count),
                machine_number("percent", pct),
                machine_number("cumulative_percent", cumulative_pct),
            }));
        }
        cumulative_count = 0;
        for (std::size_t i = 0; i < display_bins.size(); ++i) {
            const auto       &bin = display_bins[i];
            const std::string range =
                bin.inclusive_hi ? fmt::format("[{}, {}]", bin.lo_text, bin.hi_text) : fmt::format("[{}, {})", bin.lo_text, bin.hi_text);
            cumulative_count += bin.count;
            const double pct            = (total_samples > 0.0) ? (static_cast<double>(bin.count) / total_samples * 100.0) : 0.0;
            const double cumulative_pct = (total_samples > 0.0) ? (static_cast<double>(cumulative_count) / total_samples * 100.0) : 0.0;
            hist.rows.push_back({
                fmt::format("{}", i + 1),
                range,
                fmt::format("{}", bin.count),
                fmt::format("{:.2f}%", pct),
                fmt::format("{:.2f}%", cumulative_pct),
            });
        }
        tables.push_back(std::move(hist));
    }

    return tables;
}

} // namespace gentest::runner::measured
