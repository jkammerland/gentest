#include "gentest/detail/bench_stats.h"
#include "runner_json.h"
#include "runner_measured_report.h"
#include "runner_measured_report_data.h"
#include "runner_text.h"

#include <algorithm>
#include <cstddef>
#include <fmt/format.h>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace gentest::runner {
namespace {

using measured::per_item_ns;

std::string escape_tsv_cell(std::string_view text) {
    const std::string  value = repair_utf8(text);
    fmt::memory_buffer out;
    out.reserve(value.size());
    for (char ch : value) {
        switch (ch) {
        case '\\': fmt::format_to(std::back_inserter(out), "\\\\"); break;
        case '\t': fmt::format_to(std::back_inserter(out), "\\t"); break;
        case '\n': fmt::format_to(std::back_inserter(out), "\\n"); break;
        case '\r': fmt::format_to(std::back_inserter(out), "\\r"); break;
        default: out.push_back(ch); break;
        }
    }
    return fmt::to_string(out);
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
void append_tsv_metric(std::string &out, std::string_view key, std::string_view value) {
    fmt::format_to(std::back_inserter(out), "{}\t{}\n", escape_tsv_cell(key), escape_tsv_cell(value));
}

void append_tsv_metric(std::string &out, std::string_view key, double value) { append_tsv_metric(out, key, fmt::format("{}", value)); }

template <typename Int>
    requires(std::is_integral_v<Int> && !std::is_same_v<std::remove_cv_t<Int>, bool>)
[[maybe_unused]] void append_tsv_metric(std::string &out, std::string_view key, Int value) {
    append_tsv_metric(out, key, fmt::format("{}", value));
}

void append_tsv_metric(std::string &out, std::string_view key, std::size_t value) { append_tsv_metric(out, key, fmt::format("{}", value)); }

std::string escape_xml_text(std::string_view text) {
    const std::string  value = sanitize_xml_text(text);
    fmt::memory_buffer out;
    out.reserve(value.size());
    for (char ch : value) {
        switch (ch) {
        case '&': fmt::format_to(std::back_inserter(out), "&amp;"); break;
        case '<': fmt::format_to(std::back_inserter(out), "&lt;"); break;
        case '>': fmt::format_to(std::back_inserter(out), "&gt;"); break;
        case '"': fmt::format_to(std::back_inserter(out), "&quot;"); break;
        case '\'': fmt::format_to(std::back_inserter(out), "&apos;"); break;
        default: out.push_back(ch); break;
        }
    }
    return fmt::to_string(out);
}

double safe_axis_max(std::initializer_list<double> values) {
    double max_value = 0.0;
    for (double value : values) {
        max_value = std::max(max_value, value);
    }
    return (max_value > 0.0) ? max_value : 1.0;
}

double scale_x(double value, double axis_max, double left, double width) {
    const double clamped = std::clamp(value, 0.0, axis_max);
    return left + ((axis_max > 0.0) ? (clamped / axis_max) * width : 0.0);
}

std::string make_bench_summary_svg(const gentest::Case &c, const BenchResult &result) {
    constexpr double width        = 720.0;
    constexpr double height       = 180.0;
    constexpr double left_margin  = 64.0;
    constexpr double right_margin = 28.0;
    constexpr double top_margin   = 34.0;
    constexpr double plot_height  = 72.0;
    const double     plot_width   = width - left_margin - right_margin;
    const double     center_y     = top_margin + (plot_height / 2.0);
    const double     axis_max =
        safe_axis_max({result.best_ns, result.p05_ns, result.median_ns, result.mean_ns, result.p95_ns, result.worst_ns});

    const double best_x   = scale_x(result.best_ns, axis_max, left_margin, plot_width);
    const double p05_x    = scale_x(result.p05_ns, axis_max, left_margin, plot_width);
    const double median_x = scale_x(result.median_ns, axis_max, left_margin, plot_width);
    const double mean_x   = scale_x(result.mean_ns, axis_max, left_margin, plot_width);
    const double p95_x    = scale_x(result.p95_ns, axis_max, left_margin, plot_width);
    const double worst_x  = scale_x(result.worst_ns, axis_max, left_margin, plot_width);

    return fmt::format(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{0}\" height=\"{1}\" viewBox=\"0 0 {0} {1}\">"
        "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\" stroke=\"#d0d7de\"/>"
        "<text x=\"{2}\" y=\"22\" font-family=\"monospace\" font-size=\"13\" fill=\"#111827\">{3}</text>"
        "<text x=\"{2}\" y=\"40\" font-family=\"monospace\" font-size=\"11\" fill=\"#4b5563\">ns/call summary</text>"
        "<line x1=\"{4:.2f}\" y1=\"{5:.2f}\" x2=\"{9:.2f}\" y2=\"{5:.2f}\" stroke=\"#9ca3af\" stroke-width=\"3\"/>"
        "<line x1=\"{6:.2f}\" y1=\"{5:.2f}\" x2=\"{8:.2f}\" y2=\"{5:.2f}\" stroke=\"#2563eb\" stroke-width=\"8\" stroke-linecap=\"round\"/>"
        "<line x1=\"{4:.2f}\" y1=\"{10:.2f}\" x2=\"{4:.2f}\" y2=\"{11:.2f}\" stroke=\"#6b7280\" stroke-width=\"2\"/>"
        "<line x1=\"{9:.2f}\" y1=\"{10:.2f}\" x2=\"{9:.2f}\" y2=\"{11:.2f}\" stroke=\"#6b7280\" stroke-width=\"2\"/>"
        "<line x1=\"{7:.2f}\" y1=\"{12:.2f}\" x2=\"{7:.2f}\" y2=\"{13:.2f}\" stroke=\"#111827\" stroke-width=\"3\"/>"
        "<circle cx=\"{14:.2f}\" cy=\"{5:.2f}\" r=\"5\" fill=\"#f97316\" stroke=\"#9a3412\" stroke-width=\"1\"/>"
        "<text x=\"{2}\" y=\"126\" font-family=\"monospace\" font-size=\"11\" fill=\"#374151\">best {15:.3f} ns</text>"
        "<text x=\"{2}\" y=\"142\" font-family=\"monospace\" font-size=\"11\" fill=\"#374151\">p05 {16:.3f}  median {17:.3f}  mean "
        "{18:.3f}</text>"
        "<text x=\"{2}\" y=\"158\" font-family=\"monospace\" font-size=\"11\" fill=\"#374151\">p95 {19:.3f}  worst {20:.3f}  epochs {21}  "
        "iters/epoch {22}</text>"
        "<text x=\"{23}\" y=\"174\" text-anchor=\"end\" font-family=\"monospace\" font-size=\"11\" fill=\"#6b7280\">axis max {24:.3f} "
        "ns/call</text>"
        "</svg>",
        width, height, left_margin, escape_xml_text(c.name), best_x, center_y, p05_x, median_x, p95_x, worst_x, center_y - 14.0,
        center_y + 14.0, center_y - 16.0, center_y + 16.0, mean_x, result.best_ns, result.p05_ns, result.median_ns, result.mean_ns,
        result.p95_ns, result.worst_ns, result.epochs, result.iters_per_epoch, width - right_margin, axis_max);
}

std::string make_jitter_histogram_svg(const gentest::Case &c, const JitterResult &result,
                                      std::span<const gentest::detail::HistogramBin> bins) {
    constexpr double width         = 720.0;
    constexpr double height        = 220.0;
    constexpr double left_margin   = 56.0;
    constexpr double right_margin  = 28.0;
    constexpr double top_margin    = 54.0; // Leave room for the sampling subtitle above the bars.
    constexpr double bottom_margin = 44.0;
    const double     plot_width    = width - left_margin - right_margin;
    const double     plot_height   = height - top_margin - bottom_margin;

    std::size_t max_count = 0;
    double      first_lo  = 0.0;
    double      last_hi   = 0.0;
    if (!bins.empty()) {
        first_lo = bins.front().lo;
        last_hi  = bins.back().hi;
    }
    for (const auto &bin : bins) {
        max_count = std::max(max_count, bin.count);
    }
    if (max_count == 0) {
        max_count = 1;
    }

    std::string  bars;
    const double slot_width = bins.empty() ? plot_width : (plot_width / static_cast<double>(bins.size()));
    for (std::size_t i = 0; i < bins.size(); ++i) {
        const auto  &bin     = bins[i];
        const double bar_gap = std::max(2.0, slot_width * 0.12);
        const double bar_x   = left_margin + (slot_width * static_cast<double>(i)) + (bar_gap / 2.0);
        const double bar_w   = std::max(1.0, slot_width - bar_gap);
        const double bar_h   = (static_cast<double>(bin.count) / static_cast<double>(max_count)) * plot_height;
        const double bar_y   = top_margin + plot_height - bar_h;
        fmt::format_to(std::back_inserter(bars),
                       R"(<rect x="{:.2f}" y="{:.2f}" width="{:.2f}" height="{:.2f}" fill="#2563eb" opacity="0.82"/>)", bar_x, bar_y, bar_w,
                       bar_h);
    }

    const std::string subtitle = measured::jitter_averages_calls(result)
                                     ? fmt::format("batch-average jitter histogram (ns/call; {} calls/sample)", result.calls_per_sample)
                                     : "per-call jitter histogram (ns/call)";
    return fmt::format(
        "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"{0}\" height=\"{1}\" viewBox=\"0 0 {0} {1}\">"
        "<rect width=\"100%\" height=\"100%\" fill=\"#ffffff\" stroke=\"#d0d7de\"/>"
        "<text x=\"{2}\" y=\"22\" font-family=\"monospace\" font-size=\"13\" fill=\"#111827\">{3}</text>"
        "<text x=\"{2}\" y=\"40\" font-family=\"monospace\" font-size=\"11\" fill=\"#4b5563\">{14}</text>"
        "<line x1=\"{2}\" y1=\"{4:.2f}\" x2=\"{5}\" y2=\"{4:.2f}\" stroke=\"#9ca3af\" stroke-width=\"1\"/>"
        "<line x1=\"{2}\" y1=\"{6}\" x2=\"{5}\" y2=\"{6}\" stroke=\"#111827\" stroke-width=\"1\"/>"
        "{7}"
        "<text x=\"{2}\" y=\"{8}\" font-family=\"monospace\" font-size=\"11\" fill=\"#374151\">min {9:.3f} ns</text>"
        "<text x=\"{5}\" y=\"{8}\" text-anchor=\"end\" font-family=\"monospace\" font-size=\"11\" fill=\"#374151\">max {10:.3f} ns</text>"
        "<text x=\"{2}\" y=\"{11}\" font-family=\"monospace\" font-size=\"11\" fill=\"#374151\">bins {12}  peak count {13}</text>"
        "</svg>",
        width, height, left_margin, escape_xml_text(c.name), top_margin, width - right_margin, height - bottom_margin, bars, height - 20.0,
        first_lo, last_hi, height - 6.0, bins.size(), max_count, subtitle);
}

std::string make_samples_json(const gentest::Case &c, const JitterResult &result) {
    constexpr std::size_t kMaxStoredSamples = 2048;

    const std::span<const double> samples_ns   = result.samples_ns;
    const std::size_t             stored_count = std::min(samples_ns.size(), kMaxStoredSamples);
    fmt::memory_buffer            out;
    const std::string             warning = measured::jitter_sampling_warning(c, result);
    fmt::format_to(std::back_inserter(out), R"({{"mode":{},"sample_kind":{},"calls_per_sample":{},"sampling_warning":{},)",
                   json_string(measured::jitter_mode(result)), json_string(measured::jitter_sample_kind(result)), result.calls_per_sample,
                   warning.empty() ? std::string("null") : json_string(warning));
    fmt::format_to(std::back_inserter(out), R"("sample_count":{},"stored_count":{},"truncated":{},"samples_ns":[)", samples_ns.size(),
                   stored_count, (samples_ns.size() > stored_count) ? "true" : "false");
    if (stored_count == 0) {
        out.push_back(']');
        out.push_back('}');
        return fmt::to_string(out);
    }

    for (std::size_t i = 0; i < stored_count; ++i) {
        if (i != 0) {
            out.push_back(',');
        }

        const std::size_t sample_index = (stored_count == samples_ns.size()) ? i : ((i * (samples_ns.size() - 1)) / (stored_count - 1));
        fmt::format_to(std::back_inserter(out), "{}", samples_ns[sample_index]);
    }
    out.push_back(']');
    out.push_back('}');
    return fmt::to_string(out);
}

void append_measurement_attachment(std::vector<ReportAttachment> &attachments, const gentest::Case &c,
                                   const MeasurementSnapshot &snapshot) {
    if (snapshot.timings.empty()) {
        return;
    }
    auto table = measured::make_measurements_table(c.is_jitter ? "jitter" : "bench", TimeUnitMode::Ns);
    measured::append_measurements(table, c, snapshot, TimeUnitMode::Ns);

    std::string text;
    for (const auto &field : table.machine_rows.front().fields) {
        if (!text.empty()) {
            text += '\t';
        }
        text += field.key;
    }
    text += '\n';
    for (const auto &row : table.machine_rows) {
        bool first = true;
        for (const auto &field : row.fields) {
            if (!first) {
                text += '\t';
            }
            first = false;
            text += field.kind == measured::MachineValueKind::Null ? "null" : escape_tsv_cell(field.value);
        }
        text += '\n';
    }
    attachments.push_back(ReportAttachment{.name           = "measurements",
                                           .mime_type      = "text/tab-separated-values",
                                           .file_extension = ".tsv",
                                           .contents       = std::make_shared<const std::string>(std::move(text))});
}

} // namespace

std::vector<ReportAttachment> make_bench_allure_attachments(const gentest::Case &c, const BenchResult &result) {
    std::vector<ReportAttachment> attachments;

    std::string metrics = "metric\tvalue\n";
    append_tsv_metric(metrics, "name", std::string_view(c.name));
    append_tsv_metric(metrics, "suite", std::string_view(c.suite));
    append_tsv_metric(metrics, "is_baseline", c.is_baseline ? "true" : "false");
    append_tsv_metric(metrics, "items_per_call", measured::result_items_per_call(c, result));
    append_tsv_metric(metrics, "execution_mode", measured::execution_mode(result.measurement.primary));
    append_tsv_metric(metrics, "time_source", measured::time_source(result.measurement.primary));
    append_tsv_metric(metrics, "sampling_kind", measured::sampling_kind(result));
    append_tsv_metric(metrics, "epochs", result.epochs);
    append_tsv_metric(metrics, "iters_per_epoch", result.iters_per_epoch);
    append_tsv_metric(metrics, "total_iters", result.total_iters);
    append_tsv_metric(metrics, "total_items", measured::total_items(result, c));
    // per_call keys report invocation timing; only per_item keys normalize logical items.
    append_tsv_metric(metrics, "best_ns_per_call", result.best_ns);
    append_tsv_metric(metrics, "best_ns_per_item", per_item_ns(result.best_ns, c, result));
    append_tsv_metric(metrics, "median_ns_per_call", result.median_ns);
    append_tsv_metric(metrics, "median_ns_per_item", per_item_ns(result.median_ns, c, result));
    append_tsv_metric(metrics, "mean_ns_per_call", result.mean_ns);
    append_tsv_metric(metrics, "mean_ns_per_item", per_item_ns(result.mean_ns, c, result));
    append_tsv_metric(metrics, "stddev_ns_per_call", result.stddev_ns);
    append_tsv_metric(metrics, "stddev_ns_per_item", per_item_ns(result.stddev_ns, c, result));
    append_tsv_metric(metrics, "p05_ns_per_call", result.p05_ns);
    append_tsv_metric(metrics, "p05_ns_per_item", per_item_ns(result.p05_ns, c, result));
    append_tsv_metric(metrics, "p95_ns_per_call", result.p95_ns);
    append_tsv_metric(metrics, "p95_ns_per_item", per_item_ns(result.p95_ns, c, result));
    append_tsv_metric(metrics, "worst_ns_per_call", result.worst_ns);
    append_tsv_metric(metrics, "worst_ns_per_item", per_item_ns(result.worst_ns, c, result));
    append_tsv_metric(metrics, "total_time_s", result.total_time_s);
    append_tsv_metric(metrics, "measured_call_wall_time_s", measured::measured_call_wall_time(result));
    append_tsv_metric(metrics, "warmup_time_s", result.warmup_time_s);
    append_tsv_metric(metrics, "wall_time_s", result.wall_time_s);
    append_tsv_metric(metrics, "calibration_time_s", result.calibration_time_s);
    append_tsv_metric(metrics, "calibration_iters", result.calibration_iters);
    const double calls_per_sec =
        (result.total_time_s > 0.0 && result.total_iters != 0) ? (static_cast<double>(result.total_iters) / result.total_time_s) : 0.0;
    append_tsv_metric(metrics, "calls_per_sec", calls_per_sec);
    append_tsv_metric(metrics, "items_per_sec", calls_per_sec * static_cast<double>(measured::result_items_per_call(c, result)));

    attachments.push_back(ReportAttachment{
        .name           = "metrics",
        .mime_type      = "text/tab-separated-values",
        .file_extension = ".tsv",
        .contents       = std::make_shared<const std::string>(std::move(metrics)),
    });

    attachments.push_back(ReportAttachment{
        .name           = "summary-plot",
        .mime_type      = "image/svg+xml",
        .file_extension = ".svg",
        .contents       = std::make_shared<const std::string>(make_bench_summary_svg(c, result)),
    });

    append_measurement_attachment(attachments, c, result.measurement);
    return attachments;
}

std::vector<ReportAttachment> make_jitter_allure_attachments(const gentest::Case &c, const JitterResult &result, int bins) {
    std::vector<ReportAttachment> attachments;

    std::string metrics = "metric\tvalue\n";
    append_tsv_metric(metrics, "name", std::string_view(c.name));
    append_tsv_metric(metrics, "suite", std::string_view(c.suite));
    append_tsv_metric(metrics, "is_baseline", c.is_baseline ? "true" : "false");
    append_tsv_metric(metrics, "items_per_call", measured::case_items_per_call(c));
    append_tsv_metric(metrics, "execution_mode", measured::execution_mode(result.measurement.primary));
    append_tsv_metric(metrics, "time_source", measured::time_source(result.measurement.primary));
    append_tsv_metric(metrics, "sampling_kind", measured::sampling_kind(result));
    append_tsv_metric(metrics, "batch_mode", result.batch_mode ? "true" : "false");
    append_tsv_metric(metrics, "mode", measured::jitter_mode(result));
    append_tsv_metric(metrics, "sample_kind", measured::jitter_sample_kind(result));
    append_tsv_metric(metrics, "calls_per_sample", result.calls_per_sample);
    const std::string warning = measured::jitter_sampling_warning(c, result);
    if (!warning.empty()) {
        append_tsv_metric(metrics, "sampling_warning", std::string_view(warning));
    }
    append_tsv_metric(metrics, "epochs", result.epochs);
    append_tsv_metric(metrics, "samples", result.sample_count);
    append_tsv_metric(metrics, "iters_per_epoch", result.iters_per_epoch);
    append_tsv_metric(metrics, "total_iters", result.total_iters);
    append_tsv_metric(metrics, "total_items", measured::total_items(result, c));
    // Same per_call / per_item meaning as the benchmark metric attachments.
    append_tsv_metric(metrics, "min_ns_per_call", result.min_ns);
    append_tsv_metric(metrics, "min_ns_per_item", per_item_ns(result.min_ns, c, result));
    append_tsv_metric(metrics, "max_ns_per_call", result.max_ns);
    append_tsv_metric(metrics, "max_ns_per_item", per_item_ns(result.max_ns, c, result));
    append_tsv_metric(metrics, "median_ns_per_call", result.median_ns);
    append_tsv_metric(metrics, "median_ns_per_item", per_item_ns(result.median_ns, c, result));
    append_tsv_metric(metrics, "mean_ns_per_call", result.mean_ns);
    append_tsv_metric(metrics, "mean_ns_per_item", per_item_ns(result.mean_ns, c, result));
    append_tsv_metric(metrics, "stddev_ns_per_call", result.stddev_ns);
    append_tsv_metric(metrics, "stddev_ns_per_item", per_item_ns(result.stddev_ns, c, result));
    append_tsv_metric(metrics, "p05_ns_per_call", result.p05_ns);
    append_tsv_metric(metrics, "p05_ns_per_item", per_item_ns(result.p05_ns, c, result));
    append_tsv_metric(metrics, "p95_ns_per_call", result.p95_ns);
    append_tsv_metric(metrics, "p95_ns_per_item", per_item_ns(result.p95_ns, c, result));
    append_tsv_metric(metrics, "overhead_mean_ns_per_iter", result.overhead_mean_ns);
    append_tsv_metric(metrics, "overhead_sd_ns_per_iter", result.overhead_sd_ns);
    append_tsv_metric(metrics, "overhead_ratio_pct", result.overhead_ratio_pct);
    append_tsv_metric(metrics, "measured_call_wall_time_s", measured::measured_call_wall_time(result));
    append_tsv_metric(metrics, "total_time_s", result.total_time_s);
    append_tsv_metric(metrics, "warmup_time_s", result.warmup_time_s);
    append_tsv_metric(metrics, "wall_time_s", result.wall_time_s);
    append_tsv_metric(metrics, "calibration_time_s", result.calibration_time_s);
    append_tsv_metric(metrics, "calibration_iters", result.calibration_iters);

    attachments.push_back(ReportAttachment{
        .name           = "metrics",
        .mime_type      = "text/tab-separated-values",
        .file_extension = ".tsv",
        .contents       = std::make_shared<const std::string>(std::move(metrics)),
    });

    std::string                histogram = "bin\trange_lo_ns\trange_hi_ns\tinclusive_hi\tcount\tpercent\tcumulative_percent\n";
    gentest::detail::Histogram fallback_histogram;
    const auto                &hist = measured::select_jitter_histogram(result, bins, fallback_histogram);
    for (std::size_t i = 0; i < hist.bins.size(); ++i) {
        const auto &bin = hist.bins[i];
        fmt::format_to(std::back_inserter(histogram), "{}\t{}\t{}\t{}\t{}\t{}\t{}\n", i + 1, bin.lo, bin.hi,
                       bin.inclusive_hi ? "true" : "false", bin.count, bin.percent, bin.cumulative_percent);
    }
    attachments.push_back(ReportAttachment{
        .name           = "histogram",
        .mime_type      = "text/tab-separated-values",
        .file_extension = ".tsv",
        .contents       = std::make_shared<const std::string>(std::move(histogram)),
    });

    attachments.push_back(ReportAttachment{
        .name           = "histogram-plot",
        .mime_type      = "image/svg+xml",
        .file_extension = ".svg",
        .contents       = std::make_shared<const std::string>(make_jitter_histogram_svg(c, result, hist.bins)),
    });

    attachments.push_back(ReportAttachment{
        .name           = "samples",
        .mime_type      = "application/json",
        .file_extension = ".json",
        .contents       = std::make_shared<const std::string>(make_samples_json(c, result)),
    });

    append_measurement_attachment(attachments, c, result.measurement);
    return attachments;
}

} // namespace gentest::runner
