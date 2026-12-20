#pragma once

#include "gentest/detail/bench_stats.h"
#include "runner_measured_report.h"

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::runner::measured {

// Human-readable cells and typed machine fields describe the same report rows.
enum class MachineValueKind {
    String,
    Number,
    Bool,
    Null,
};

struct MachineField {
    std::string      key;
    std::string      value;
    MachineValueKind kind = MachineValueKind::String;
};

struct MachineRow {
    std::vector<MachineField> fields;
};

struct ReportTable {
    std::string                           title;
    std::string                           id;
    std::string                           report;
    std::vector<std::string>              headers;
    std::vector<std::vector<std::string>> rows;
    std::vector<bool>                     right_align;
    std::vector<MachineRow>               machine_rows;
    std::vector<std::string>              warnings;
};

std::vector<ReportTable> build_bench_report_tables(std::span<const BenchReportRow> rows, const CliOptions &opt);
std::vector<ReportTable> build_jitter_report_tables(std::span<const JitterReportRow> rows, const CliOptions &opt);

// Named timing observations also supply the Allure measurements attachment.
ReportTable make_measurements_table(std::string_view kind, TimeUnitMode mode);
void        append_measurements(ReportTable &table, const gentest::Case &c, const MeasurementSnapshot &snapshot, TimeUnitMode mode);

// Keep normalization and sampling metadata consistent across output formats.
std::uint64_t case_items_per_call(const gentest::Case &c);
std::uint64_t result_items_per_call(const gentest::Case &c, const BenchResult &result);
std::uint64_t result_items_per_call(const gentest::Case &c, const JitterResult &);

template <typename Result> double per_item_ns(double ns_per_call, const gentest::Case &c, const Result &result) {
    return ns_per_call / static_cast<double>(result_items_per_call(c, result));
}

std::string_view execution_mode(const PrimaryMeasurement &primary);
std::string_view time_source(const PrimaryMeasurement &primary);
std::string_view sampling_kind(const BenchResult &result);
std::string_view sampling_kind(const JitterResult &result);
double           measured_call_wall_time(const BenchResult &result);
double           measured_call_wall_time(const JitterResult &result);
double           total_items(const BenchResult &result, const gentest::Case &c);
double           total_items(const JitterResult &result, const gentest::Case &c);

bool             jitter_averages_calls(const JitterResult &result);
std::string_view jitter_mode(const JitterResult &result);
std::string_view jitter_sample_kind(const JitterResult &result);
std::string      jitter_sampling_warning(const gentest::Case &c, const JitterResult &result);

const gentest::detail::Histogram &select_jitter_histogram(const JitterResult &result, int bins,
                                                          gentest::detail::Histogram &fallback_histogram);

} // namespace gentest::runner::measured
