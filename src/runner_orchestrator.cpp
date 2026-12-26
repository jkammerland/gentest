#include "runner_orchestrator.h"

#include "benchmark_internal.h"
#include "runner_debug.h"
#include "runner_fixture_runtime.h"
#include "runner_json.h"
#include "runner_measured_executor.h"
#include "runner_measured_report.h"
#include "runner_output.h"
#include "runner_replay.h"
#include "runner_reporting.h"
#include "runner_selector.h"
#include "runner_tag_utils.h"
#include "runner_test_executor.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fmt/format.h>
#include <functional>
#include <iterator>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <tuple>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace gentest::runner {
namespace {

using Outcome         = gentest::runner::Outcome;
using CaseResult      = gentest::runner::CaseResult;
using SelectionStatus = gentest::runner::SelectionStatus;

struct SharedFixtureRunGuard {
    gentest::runner::detail::SharedFixtureRuntimeSession session{};
    bool                                                 setup_ok    = true;
    bool                                                 teardown_ok = true;
    bool                                                 finalized   = false;
    std::vector<std::string>                             setup_errors;
    std::vector<std::string>                             teardown_errors;

    explicit SharedFixtureRunGuard(bool machine_report) {
        setup_ok = gentest::runner::detail::setup_shared_fixture_runtime(setup_errors, session, machine_report);
    }

    void finalize() {
        if (!finalized) {
            teardown_ok = gentest::runner::detail::teardown_shared_fixture_runtime(teardown_errors, session);
            finalized   = true;
        }
    }

    bool ok() const { return setup_ok && teardown_ok; }
    bool gate_rejected() const { return session.gate_rejected; }

    ~SharedFixtureRunGuard() { finalize(); }
};

struct OrchestratorState {
    bool                                              color_output   = true;
    bool                                              record_results = false;
    gentest::runner::RunAccumulator                   acc;
    std::vector<gentest::runner::MeasuredReportIssue> measured_report_issues;
};

std::string join_span(std::span<const std::string_view> items, char sep) {
    std::size_t total_size = items.empty() ? 0 : (items.size() - 1);
    for (std::string_view item : items) {
        total_size += item.size();
    }

    fmt::memory_buffer out;
    out.reserve(total_size);
    for (std::size_t i = 0; i < items.size(); ++i) {
        if (i != 0) {
            out.push_back(sep);
        }
        fmt::format_to(std::back_inserter(out), "{}", items[i]);
    }
    return fmt::to_string(out);
}

std::string format_list_sections(const gentest::Case &test) {
    if (test.tags.empty() && test.requirements.empty() && !test.should_skip && test.owner.empty()) {
        return {};
    }

    fmt::memory_buffer sections;
    fmt::format_to(std::back_inserter(sections), " [gentest:");
    bool first = true;

    const auto append_separator = [&] {
        if (!first) {
            sections.push_back(';');
        }
        first = false;
    };

    if (!test.tags.empty()) {
        append_separator();
        fmt::format_to(std::back_inserter(sections), "tags={}", join_span(test.tags, ','));
    }
    if (!test.requirements.empty()) {
        append_separator();
        fmt::format_to(std::back_inserter(sections), "requires={}", join_span(test.requirements, ','));
    }
    if (test.should_skip) {
        append_separator();
        if (test.skip_reason.empty()) {
            fmt::format_to(std::back_inserter(sections), "skip");
        } else {
            fmt::format_to(std::back_inserter(sections), "skip={}", test.skip_reason);
        }
    }
    if (!test.owner.empty()) {
        append_separator();
        fmt::format_to(std::back_inserter(sections), "owner={}", test.owner);
    }

    sections.push_back(']');
    return fmt::to_string(sections);
}

void append_json_key(fmt::memory_buffer &out, std::string_view key) {
    append_json_string(out, key);
    out.push_back(':');
}

void append_json_string_array(fmt::memory_buffer &out, std::span<const std::string_view> values) {
    out.push_back('[');
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (i != 0) {
            out.push_back(',');
        }
        append_json_string(out, values[i]);
    }
    out.push_back(']');
}

std::string_view inventory_kind(const gentest::Case &test) {
    if (test.is_jitter) {
        return "jitter";
    }
    if (test.is_benchmark) {
        return "bench";
    }
    return "test";
}

std::string_view inventory_fixture_lifetime(gentest::FixtureLifetime lifetime) {
    switch (lifetime) {
    case gentest::FixtureLifetime::None: return "none";
    case gentest::FixtureLifetime::MemberEphemeral: return "local";
    case gentest::FixtureLifetime::MemberSuite: return "suite";
    case gentest::FixtureLifetime::MemberGlobal: return "global";
    }
    return "unknown";
}

std::string format_inventory_case_json(const gentest::Case &test) {
    fmt::memory_buffer out;
    out.reserve(256 + test.name.size() + test.file.size() + test.owner.size());
    out.push_back('{');
    append_json_key(out, "name");
    append_json_string(out, test.name);
    out.push_back(',');
    append_json_key(out, "file");
    append_json_string(out, test.file);
    fmt::format_to(std::back_inserter(out), ",\"line\":{}", test.line);
    out.push_back(',');
    append_json_key(out, "kind");
    append_json_string(out, inventory_kind(test));
    out.push_back(',');
    fmt::format_to(std::back_inserter(out), "\"is_death\":{},", test.is_death ? "true" : "false");
    append_json_key(out, "tags");
    append_json_string_array(out, test.tags);
    out.push_back(',');
    append_json_key(out, "requirements");
    append_json_string_array(out, test.requirements);
    out.push_back(',');
    append_json_key(out, "owner");
    append_json_string(out, test.owner);
    fmt::format_to(std::back_inserter(out), ",\"skipped\":{}", test.should_skip ? "true" : "false");
    out.push_back(',');
    append_json_key(out, "skipReason");
    append_json_string(out, test.skip_reason);
    out.push_back(',');
    append_json_key(out, "fixture");
    append_json_string(out, test.fixture);
    out.push_back(',');
    append_json_key(out, "fixtureLifetime");
    append_json_string(out, inventory_fixture_lifetime(test.fixture_lifetime));
    out.push_back(',');
    append_json_key(out, "suite");
    append_json_string(out, test.suite);
    fmt::format_to(std::back_inserter(out), R"(,"async":{},"baseline":{},"itemsPerCall":{})", test.is_async ? "true" : "false",
                   test.is_baseline ? "true" : "false", test.items_per_call);
    out.push_back('}');
    return fmt::to_string(out);
}

void record_runner_level_failure(OrchestratorState &state, std::string_view name, std::string message) {
    gentest::runner::record_runner_level_failure(state.acc, name, std::move(message));
}

std::string measured_issue_message(const MeasurementCaseFailure &failure, std::string_view failure_message) {
    if (failure.skipped) {
        if (failure.infra_failure) {
            const std::string issue = failure.reason.empty() ? std::string("shared fixture unavailable") : failure.reason;
            return fmt::format("BLOCKED: {}", issue);
        }
        return failure.reason.empty() ? std::string("SKIP") : fmt::format("SKIP: {}", failure.reason);
    }
    if (failure.xfail || failure.xpass) {
        const std::string_view outcome = failure.xfail ? "XFAIL" : "XPASS";
        return failure.xfail_reason.empty() ? std::string(outcome) : fmt::format("{}: {}", outcome, failure.xfail_reason);
    }
    if (!failure_message.empty()) {
        return std::string(failure_message);
    }
    if (!failure.reason.empty()) {
        return failure.reason;
    }
    return "measured case failed";
}

CaseResult make_measured_failure_result(const MeasurementCaseFailure &failure, std::string_view failure_message) {
    CaseResult result;
    result.logs = failure.logs;
    if (failure.skipped) {
        if (failure.infra_failure) {
            result.skipped          = true;
            result.outcome          = Outcome::Blocked;
            result.time_s           = failure.time_s;
            const std::string issue = failure.reason.empty() ? std::string("shared fixture unavailable") : failure.reason;
            result.skip_reason      = fmt::format("blocked: {}", issue);
            result.summary_issues.push_back(fmt::format("BLOCKED: {}", issue));
            return result;
        }
        result.skipped     = true;
        result.outcome     = Outcome::Skip;
        result.time_s      = failure.time_s;
        result.skip_reason = failure.reason;
        return result;
    }

    if (failure.xfail) {
        result.skipped      = true;
        result.outcome      = Outcome::XFail;
        result.time_s       = failure.time_s;
        result.xfail_reason = failure.xfail_reason;
        result.skip_reason  = failure.xfail_reason.empty() ? std::string("xfail") : fmt::format("xfail: {}", failure.xfail_reason);
        return result;
    }
    if (failure.xpass) {
        result.outcome      = Outcome::XPass;
        result.time_s       = failure.time_s;
        result.xfail_reason = failure.xfail_reason;
        result.failures.push_back(xpass_message(failure));
        result.summary_issues.push_back(measured_issue_message(failure, failure_message));
        return result;
    }

    result.outcome = Outcome::Fail;
    result.time_s  = failure.time_s;
    std::string issue;
    if (!failure_message.empty()) {
        issue = std::string(failure_message);
    } else if (!failure.reason.empty()) {
        issue = failure.reason;
    } else {
        issue = "measured case failed";
    }
    result.failures.push_back(std::move(issue));
    for (const auto &other : failure.other_failures) {
        result.failures.push_back(other.message);
    }
    result.summary_issues = result.failures;
    return result;
}

CaseResult make_measured_success_result(double wall_time_s, std::vector<std::string> logs, std::vector<ReportAttachment> attachments = {}) {
    CaseResult result;
    result.logs        = std::move(logs);
    result.time_s      = wall_time_s;
    result.outcome     = Outcome::Pass;
    result.attachments = std::move(attachments);
    return result;
}

void record_measured_result(OrchestratorState &state, const gentest::Case &c, CaseResult result) {
    if (!state.record_results && result.summary_issues.empty()) {
        return;
    }
    gentest::runner::record_case_result(state.acc, c, std::move(result), state.record_results);
}

void record_measured_report_issues(OrchestratorState &state, const gentest::Case &c, const MeasurementCaseFailure &failure,
                                   std::string_view failure_message) {
    const auto add_issue = [&](std::string message) {
        state.measured_report_issues.push_back(MeasuredReportIssue{
            .name           = std::string(c.name),
            .file           = std::string(c.file),
            .line           = c.line,
            .message        = std::move(message),
            .infrastructure = failure.infra_failure,
        });
    };
    add_issue(measured_issue_message(failure, failure_message));
    if (failure.xfail) {
        return;
    }
    for (const auto &other : failure.other_failures) {
        add_issue(other.message);
    }
}

void record_measured_failure(OrchestratorState &state, const gentest::Case &c, const MeasurementCaseFailure &failure,
                             std::string_view failure_message) {
    record_measured_report_issues(state, c, failure, failure_message);
    if (failure.xpass) {
        gentest::runner::add_error_annotation(state.acc, c.file, c.line, c.name, xpass_message(failure));
    } else if (!failure.skipped && !failure.xfail) {
        std::string_view source_file = c.file;
        unsigned         source_line = c.line;
        if (!failure.source_file.empty() && failure.source_line != 0) {
            source_file = failure.source_file;
            source_line = failure.source_line;
        }
        const std::string_view annotation_message = !failure.reason.empty() ? std::string_view(failure.reason) : failure_message;
        gentest::runner::add_error_annotation(state.acc, source_file, source_line, c.name,
                                              annotation_message.empty() ? std::string_view("measured case failed") : annotation_message);
        for (const auto &other : failure.other_failures) {
            const bool located = !other.file.empty() && other.line != 0;
            gentest::runner::add_error_annotation(state.acc, located ? std::string_view(other.file) : c.file, located ? other.line : c.line,
                                                  c.name, other.message);
        }
    }
    record_measured_result(state, c, make_measured_failure_result(failure, failure_message));
}

bool is_machine_measured_report(const CliOptions &opt) {
    return opt.measured_report_format == MeasuredReportFormat::Csv || opt.measured_report_format == MeasuredReportFormat::Json;
}

std::string_view machine_measured_report_format_name(const CliOptions &opt) {
    return opt.measured_report_format == MeasuredReportFormat::Json ? std::string_view("json") : std::string_view("csv");
}

// Call this before the first case, which can change the working directory.
auto report_config(const CliOptions &opt) -> ReportConfig {
    std::error_code ec;
    return {.junit_path      = opt.junit_path,
            .allure_dir      = opt.allure_dir,
            .executable      = opt.executable,
            .records_dir     = opt.records_dir,
            .utf8_paths      = opt.utf8_paths,
            .start_directory = std::filesystem::current_path(ec)};
}

// An invocation that fails before any case runs still replaces requested reports, so a
// report left by an earlier run cannot be mistaken for this one. Previews write nothing.
int fail_before_execution(const CliOptions &opt, const std::string &message, int exit_code = 1) {
    fmt::print(stderr, "{}\n", message);
    if (opt.mode == Mode::Execute && (opt.junit_path || opt.allure_dir)) {
        RunAccumulator acc;
        record_runner_level_failure(acc, "gentest/selection", message);
        write_reports(acc, report_config(opt));
        // The first entry is the message already printed; later ones are report-write failures.
        for (std::size_t i = 1; i < acc.infra_errors.size(); ++i)
            fmt::print(stderr, "{}\n", acc.infra_errors[i]);
    }
    return exit_code;
}

int reject_machine_measured_report_unmeasured_selection(const CliOptions &opt) {
    return fail_before_execution(
        opt, fmt::format("error: --report-format={} requires a measured-only selection; use --kind=bench, --kind=jitter, or a "
                         "measured-only filter",
                         machine_measured_report_format_name(opt)));
}

bool report_stdout_result(bool written, std::string_view what) {
    // stderr can go to the same full disk, and fmt::print() would throw.
    if (!written)
        (void)std::fprintf(stderr, "error: failed to write the %.*s to stdout\n", static_cast<int>(what.size()), what.data());
    return written;
}

// Scripts read listings, so a truncated one must not look complete. A main() can
// redirect std::cout, so this writes to the C stream.
int print_listing(std::string_view text) {
    bool written = false;
    try {
        fmt::print("{}", text);
        written = std::fflush(stdout) == 0 && std::ferror(stdout) == 0;
    } catch (const std::exception &) {
        // Depending on the C library, fmt::print() throws or drops a failed write.
        written = false;
    }
    return report_stdout_result(written, "listing") ? 0 : 1;
}

// NOLINTNEXTLINE(bugprone-easily-swappable-parameters)
bool print_empty_machine_measured_report(const CliOptions &opt, bool include_bench_report, bool include_jitter_report) {
    return report_stdout_result(
        gentest::runner::print_measured_report(std::span<const BenchReportRow>{}, std::span<const JitterReportRow>{}, opt,
                                               std::span<const MeasuredReportIssue>{}, include_bench_report, include_jitter_report),
        "measured report");
}

std::vector<MeasuredReportIssue> collect_measured_report_issues(const RunAccumulator                &acc,
                                                                std::span<const MeasuredReportIssue> measured_issues) {
    // One case can record many distinct failures, so look up repeats by hash. The set holds indices into `issues`.
    std::vector<MeasuredReportIssue> issues;
    const auto                       hash = [&](std::size_t index) {
        const auto &issue = issues[index];
        return std::hash<std::string_view>{}(issue.name) ^ (std::hash<std::string_view>{}(issue.message) * 31);
    };
    const auto same = [&](std::size_t lhs, std::size_t rhs) {
        const auto key = [&](std::size_t index) {
            const auto &issue = issues[index];
            return std::tie(issue.name, issue.file, issue.line, issue.message);
        };
        return key(lhs) == key(rhs);
    };
    std::unordered_set<std::size_t, decltype(hash), decltype(same)> seen(0, hash, same);

    const auto append_unique = [&](MeasuredReportIssue issue) {
        const bool infrastructure = issue.infrastructure;
        issues.push_back(std::move(issue));
        if (const auto [existing, added] = seen.insert(issues.size() - 1); !added) {
            issues.pop_back();
            issues[*existing].infrastructure = issues[*existing].infrastructure || infrastructure;
        }
    };

    const std::unordered_set<std::string_view> infra_errors(acc.infra_errors.begin(), acc.infra_errors.end());
    for (const auto &item : acc.failure_items) {
        for (const auto &issue : item.issues) {
            append_unique(MeasuredReportIssue{
                .name           = item.name,
                .file           = item.file,
                .line           = item.line,
                .message        = issue,
                .infrastructure = infra_errors.contains(issue),
            });
        }
    }
    for (const auto &issue : measured_issues) {
        append_unique(issue);
    }
    return issues;
}

std::string format_run_summary(const TestCounters &counters, const TimedRunStatus &bench_status, const TimedRunStatus &jitter_status,
                               const RunAccumulator &acc) {
    const std::size_t passed_count  = counters.passed + bench_status.passed + jitter_status.passed;
    const std::size_t total_count   = counters.total + bench_status.total + jitter_status.total;
    const std::size_t failed_count  = counters.failed + bench_status.failed + jitter_status.failed + acc.infra_errors.size();
    const std::size_t skipped_count = counters.skipped + bench_status.skipped + jitter_status.skipped;
    const std::size_t blocked_count = counters.blocked + bench_status.blocked + jitter_status.blocked;

    fmt::memory_buffer summary;
    fmt::format_to(std::back_inserter(summary), "Summary: passed {}/{}; failed {}; skipped {}; blocked {}; xfail {}; xpass {}.\n",
                   passed_count, total_count, failed_count, skipped_count, blocked_count,
                   counters.xfail + bench_status.xfail + jitter_status.xfail, counters.xpass + bench_status.xpass + jitter_status.xpass);
    if (!acc.failure_items.empty()) {
        fmt::format_to(std::back_inserter(summary), "Failed tests:\n");
        for (const auto &item : acc.failure_items) {
            if (!item.file.empty() && item.line != 0) {
                fmt::format_to(std::back_inserter(summary), "  {} ({}:{}):\n", item.name, item.file, item.line);
            } else {
                fmt::format_to(std::back_inserter(summary), "  {}:\n", item.name);
            }
            // One case can record many distinct failures, so look repeats up by hash.
            std::unordered_set<std::string_view> printed;
            for (const auto &issue : item.issues) {
                if (printed.insert(issue).second) {
                    fmt::format_to(std::back_inserter(summary), "    {}\n", issue);
                }
            }
        }
    }
    return fmt::to_string(summary);
}

void print_failure_reruns(const CliOptions &opt, std::span<const gentest::Case> cases, std::span<const std::size_t> selected,
                          std::span<const FailureSummary> failures) {
    if (failures.empty() || !opt.executable)
        return;

    // Index only distinct failures, even when a large selection repeats.
    std::unordered_map<std::string_view, const gentest::Case *> matches;
    for (const auto &failure : failures)
        matches.try_emplace(failure.name, nullptr);

    // run_sorted_cases groups equal names together. Check both neighbors in
    // the full inventory because a selector can hide a duplicate.
    for (const auto index : selected) {
        const auto &test  = cases[index];
        const auto  match = matches.find(test.name);
        if (match == matches.end())
            continue;
        if ((index > 0 && cases[index - 1].name == test.name) || (index + 1 < cases.size() && cases[index + 1].name == test.name))
            continue;

        match->second = &test;
    }

    // Consume each name at its first failure, preserving execution order.
    for (const auto &failure : failures) {
        const auto match = matches.extract(failure.name);
        if (match && match.mapped()) {
            if (const auto rerun = failure_rerun_command(opt, *match.mapped()); !rerun.empty())
                fmt::print(stderr, "Rerun: {}\n", rerun);
        }
    }
}

int run_execution(std::span<const gentest::Case> kCases, const CliOptions &opt, const SelectionResult &selection) {
    // Validate manual registrations as well as generated ones, before shared/local fixture setup.
    for (const auto index : selection.idxs) {
        if (const auto error = gentest::detail::validate_benchmark_options(kCases[index]); !error.empty()) {
            return fail_before_execution(opt, fmt::format("invalid benchmark metadata for {}: {}", kCases[index].name, error));
        }
    }

    const auto &test_idxs   = selection.test_idxs;
    const auto &bench_idxs  = selection.bench_idxs;
    const auto &jitter_idxs = selection.jitter_idxs;
    const auto  reports     = report_config(opt);

    OrchestratorState state{};
    state.color_output   = opt.color_output;
    state.record_results = (opt.junit_path != nullptr) || (opt.allure_dir != nullptr) || (opt.records_dir != nullptr);
    gentest::detail::RecordingRunScope   recording_run(state.record_results);
    gentest::detail::AssertionBreakScope assertion_break(opt.break_on_failure);
    FailureLogScope                      failure_logs(opt.failure_logs);

    SharedFixtureRunGuard fixture_guard(is_machine_measured_report(opt));
    TestCounters          counters;

    if (!fixture_guard.setup_ok) {
        for (const auto &message : fixture_guard.setup_errors) {
            record_runner_level_failure(state, "gentest/shared_fixture_setup", message);
        }
    }
    const bool fixture_runtime_blocked = fixture_guard.gate_rejected();

    bool tests_stopped = false;
    if (!fixture_runtime_blocked && !test_idxs.empty()) {
        TestRunContext test_state{};
        test_state.color_output   = state.color_output;
        test_state.record_results = state.record_results;
        test_state.output_mode    = opt.output_mode;
        test_state.failure_logs   = opt.failure_logs;
        test_state.async_log_tail = opt.async_log_tail;
        test_state.acc            = &state.acc;
        for (std::size_t iter = 0; iter < opt.repeat_n; ++iter) {
            const auto seed       = iteration_shuffle_seed(opt.shuffle_seed, iter);
            const auto test_plans = gentest::runner::build_suite_execution_plan(
                kCases, std::span<const std::size_t>{test_idxs.data(), test_idxs.size()}, opt.shuffle, seed);
            if (opt.shuffle) {
                fmt::print("Shuffle seed: {} (iteration {}/{}; base seed {})\n", seed, iter + 1, opt.repeat_n, opt.shuffle_seed);
                if (const auto replay = iteration_replay_command(opt, seed); !replay.empty()) {
                    fmt::print("Replay iteration: {}\n", replay);
                }
                (void)std::fflush(stdout);
            }
            tests_stopped = gentest::runner::run_tests_once(test_state, kCases, test_plans, opt.fail_fast, counters);
            if (opt.output_mode == OutputMode::Compact) {
                fmt::print("\n");
            }
            if (tests_stopped)
                break;
        }
    }

    TimedRunStatus               bench_status{};
    TimedRunStatus               jitter_status{};
    std::vector<BenchReportRow>  bench_report_rows;
    std::vector<JitterReportRow> jitter_report_rows;
    if (!fixture_runtime_blocked && !(opt.fail_fast && tests_stopped)) {
        bench_status = gentest::runner::run_selected_benches(
            kCases, std::span<const std::size_t>{bench_idxs.data(), bench_idxs.size()}, opt, opt.fail_fast,
            [&](const gentest::Case &measured, const gentest::runner::BenchResult &result) {
                std::vector<ReportAttachment> attachments;
                if (opt.allure_dir != nullptr) {
                    attachments = make_bench_allure_attachments(measured, result);
                }
                record_measured_result(state, measured,
                                       make_measured_success_result(result.wall_time_s, result.logs, std::move(attachments)));
            },
            [&](const gentest::Case &measured, const MeasurementCaseFailure &failure, std::string_view failure_message) {
                record_measured_failure(state, measured, failure, failure_message);
            },
            &bench_report_rows);
    }
    if (!fixture_runtime_blocked && !(opt.fail_fast && (tests_stopped || bench_status.stopped))) {
        jitter_status = gentest::runner::run_selected_jitters(
            kCases, std::span<const std::size_t>{jitter_idxs.data(), jitter_idxs.size()}, opt, opt.fail_fast,
            [&](const gentest::Case &measured, const gentest::runner::JitterResult &result) {
                std::vector<ReportAttachment> attachments;
                if (opt.allure_dir != nullptr) {
                    attachments = make_jitter_allure_attachments(measured, result, opt.jitter_bins);
                }
                record_measured_result(state, measured,
                                       make_measured_success_result(result.wall_time_s, result.logs, std::move(attachments)));
            },
            [&](const gentest::Case &measured, const MeasurementCaseFailure &failure, std::string_view failure_message) {
                record_measured_failure(state, measured, failure, failure_message);
            },
            &jitter_report_rows);
    }

    // Lazy fixture setup can fail during acquisition after the run has begun.
    // Keep those failures in the runner report as well as blocking dependents.
    const auto reported_setup_errors = fixture_guard.setup_errors.size();
    if (fixture_guard.session.owns_gate)
        gentest::runner::detail::collect_shared_fixture_setup_errors(fixture_guard.setup_errors);
    if (fixture_guard.setup_errors.size() != reported_setup_errors)
        fixture_guard.setup_ok = false;
    for (std::size_t i = reported_setup_errors; i < fixture_guard.setup_errors.size(); ++i)
        record_runner_level_failure(state, "gentest/shared_fixture_setup", fixture_guard.setup_errors[i]);

    fixture_guard.finalize();
    if (!fixture_guard.teardown_ok) {
        if (fixture_guard.teardown_errors.empty()) {
            record_runner_level_failure(state, "gentest/shared_fixture_teardown", "shared fixture teardown failed");
        } else {
            for (const auto &message : fixture_guard.teardown_errors) {
                record_runner_level_failure(state, "gentest/shared_fixture_teardown", message);
            }
        }
    }

    prepare_record_reports(state.acc, *recording_run.session, reports);
    if (state.record_results) {
        const bool ran_any_case = !selection.idxs.empty();
        bool       should_write = false;
        if (opt.junit_path != nullptr) {
            should_write = ran_any_case || !state.acc.infra_errors.empty();
        } else if (opt.allure_dir != nullptr) {
            should_write = !state.acc.report_items.empty() || !state.acc.infra_errors.empty();
        }
        if (should_write) {
            write_reports(state.acc, reports);
        }
    }

    const bool machine_measured_report = is_machine_measured_report(opt);
    const bool measured_only_selection = test_idxs.empty() && (!bench_idxs.empty() || !jitter_idxs.empty());

    if (opt.github_annotations) {
        gentest::runner::emit_github_annotations(state.acc, machine_measured_report ? stderr : stdout);
    }

    bool       report_printed          = true;
    const bool selected_measured_cases = !bench_idxs.empty() || !jitter_idxs.empty();
    const bool ran_measured_cases      = bench_status.total != 0 || jitter_status.total != 0;
    if (ran_measured_cases || (machine_measured_report && measured_only_selection && selected_measured_cases)) {
        const auto issues = collect_measured_report_issues(state.acc, state.measured_report_issues);
        const bool include_bench_report =
            (bench_status.total != 0) || (machine_measured_report && measured_only_selection && !bench_idxs.empty());
        const bool include_jitter_report =
            (jitter_status.total != 0) || (machine_measured_report && measured_only_selection && !jitter_idxs.empty());
        report_printed = report_stdout_result(gentest::runner::print_measured_report(bench_report_rows, jitter_report_rows, opt, issues,
                                                                                     include_bench_report, include_jitter_report),
                                              "measured report");
        // Without a blank line, Markdown reads the summary as another table row.
        if (opt.measured_report_format == MeasuredReportFormat::Markdown)
            fmt::print("\n");
    }

    if (!selection.idxs.empty() || !state.acc.failure_items.empty()) {
        const std::string summary = format_run_summary(counters, bench_status, jitter_status, state.acc);
        if (machine_measured_report && measured_only_selection) {
            if (!state.acc.failure_items.empty() || !state.acc.infra_errors.empty()) {
                fmt::print(stderr, "{}", summary);
            }
        } else {
            fmt::print("{}", summary);
        }
    }

    print_failure_reruns(opt, kCases, selection.idxs, state.acc.failure_items);

    const bool ok = (counters.failures == 0) && (counters.blocked == 0) && bench_status.ok && jitter_status.ok && fixture_guard.ok() &&
                    state.acc.infra_errors.empty() && report_printed;
    if (!ok)
        return 1;

    // Infrastructure and teardown failures take precedence over a skipped result.
    const auto total   = counters.total + bench_status.total + jitter_status.total;
    const auto skipped = counters.skipped + bench_status.skipped + jitter_status.skipped;
    const auto xfail   = counters.xfail + bench_status.xfail + jitter_status.xfail;
    return total != 0 && skipped == total && xfail == 0 ? opt.skip_return_code : 0;
}

int write_empty_execution_reports(const CliOptions &opt) {
    const bool                         recording = opt.junit_path || opt.allure_dir || opt.records_dir;
    gentest::detail::RecordingRunScope run(recording);
    RunAccumulator                     acc;
    const auto                         reports = report_config(opt);
    prepare_record_reports(acc, *run.session, reports);
    if (opt.junit_path || opt.allure_dir)
        write_reports(acc, reports);
    if (opt.github_annotations)
        emit_github_annotations(acc, stderr);
    for (const auto &error : acc.infra_errors)
        fmt::print(stderr, "{}\n", error);
    return acc.infra_errors.empty() ? 0 : 1;
}

} // namespace

int run_from_options(std::span<const gentest::Case> kCases, const CliOptions &opt) {
    switch (opt.mode) {
    case Mode::Help:
#ifdef GENTEST_VERSION_STR
        fmt::print("gentest v{}\n", GENTEST_VERSION_STR);
#else
        fmt::print("gentest v{}\n", "0.0.0");
#endif
        fmt::print("Usage: [options]\n");
        fmt::print("  --help                Show this help\n");
        fmt::print("  --list-tests          List test names (one per line)\n");
        fmt::print("  --list-selected       Preview selected names without running fixtures/cases\n");
        fmt::print("  --list                List tests with metadata\n");
        fmt::print("  --list-tags           List distinct available tags (ASCII lowercase)\n");
        fmt::print("  --list-json           List test inventory as JSON\n");
        fmt::print("  --records=DIR         Export runtime records to a fresh run bundle\n");
        fmt::print("  --list-death          List death test names (one per line)\n");
        fmt::print("  --list-benches        List benchmark/jitter names (one per line)\n");
        fmt::print("  --run=<name>          Run one case by full name or unique suffix\n");
        fmt::print("  --filter=<pattern>    Run cases matching wildcard pattern (*, ?)\n");
        fmt::print("  --tag=<tag>           Include any matching tag (repeatable, ASCII case-insensitive)\n");
        fmt::print("  --exclude-tag=<tag>   Exclude any matching tag (repeatable)\n");
        fmt::print("  --exclude=<pattern>   Exclude matching names (*, ?, repeatable, case-sensitive)\n");
        fmt::print("  --kind=<kind>         Restrict to kind: all|test|bench|jitter (default all)\n");
        fmt::print("  --include-death       Allow running death tests\n");
        fmt::print("  --skip-return-code=N  Exit N (4..255) when every selected case skips\n");
        fmt::print("  --no-color            Disable colorized output (also disabled for dumb/captured output)\n");
        fmt::print("  --github-annotations  Emit GitHub Actions annotations (::error ...) on failures\n");
        fmt::print("  --junit=<file>        Write JUnit XML report to file\n");
        fmt::print("  --allure-dir=<dir>    Write Allure result JSON files into directory\n");
        fmt::print("  --time-unit=<mode>    Time display unit: auto|ns (default auto)\n");
        fmt::print("  --report-format=<mode> Measured reports: table|markdown|csv|json (default table)\n");
        fmt::print("  --fail-fast           Stop after the first failing case\n");
        fmt::print("  --break-on-failure    Trap at a failing assertion (requires a debugger to continue)\n");
        fmt::print("  --output=<mode>       Test output: full|compact|failures-only (default full)\n");
        fmt::print("  --log-output=<mode>   gentest logs: all|failures (default failures for compact/failures-only)\n");
        fmt::print("  --fail-on-empty       Fail when execution/preview selects no cases\n");
        fmt::print("  --repeat=N            Repeat selected tests N times (1..1000000, default 1)\n");
        fmt::print("  --async-log-tail=N    Live async log lines per case (default 5, 0 disables)\n");
        fmt::print("  --shuffle             Shuffle tests (respects fixture/grouping)\n");
        fmt::print("  --seed N              Base shuffle seed; each repeat prints its own replay seed\n");
        fmt::print("\nBenchmark options:\n");
        fmt::print("  --bench-table         Print a summary table per suite (runs benches)\n");
        fmt::print("  --bench-min-epoch-time-s=<sec>  Minimum epoch time\n");
        fmt::print("  --bench-epochs=<N>    Measurement epochs (at least 1, default 12)\n");
        fmt::print("  --bench-warmup=<N>    Warmup epochs (default 1)\n");
        fmt::print("  --bench-min-total-time-s=<sec>  Min total time per benchmark (may exceed --bench-epochs)\n");
        fmt::print("  --bench-max-total-time-s=<sec>  Max total time per benchmark\n");
        fmt::print("\nJitter options:\n");
        fmt::print("  --jitter-bins=<N>     Histogram bins (1..10000, default 10)\n");
        return 0;
    case Mode::ListTags: {
        std::vector<std::string> tags;
        for (const auto &test : kCases) {
            for (auto tag : test.tags) {
                if (tag.empty())
                    continue;
                std::string normalized(tag);
                for (char &ch : normalized) {
                    if (ch >= 'A' && ch <= 'Z')
                        ch = static_cast<char>(ch - 'A' + 'a');
                }
                tags.push_back(std::move(normalized));
            }
        }
        std::ranges::sort(tags);
        const auto duplicates = std::ranges::unique(tags);
        tags.erase(duplicates.begin(), duplicates.end());

        std::string listing;
        for (const auto &tag : tags)
            fmt::format_to(std::back_inserter(listing), "{}\n", tag);
        return print_listing(listing);
    }
    case Mode::ListTests: {
        std::string listing;
        for (const auto &t : kCases)
            fmt::format_to(std::back_inserter(listing), "{}\n", t.name);
        return print_listing(listing);
    }
    case Mode::ListMeta: {
        std::string listing;
        for (const auto &test : kCases) {
            const std::string sections = format_list_sections(test);
            fmt::format_to(std::back_inserter(listing), "{}{} ({}:{})\n", test.name, sections, test.file, test.line);
        }
        return print_listing(listing);
    }
    case Mode::ListJson: {
        std::string listing = "[\n";
        for (std::size_t i = 0; i < kCases.size(); ++i) {
            const auto json_case = format_inventory_case_json(kCases[i]);
            fmt::format_to(std::back_inserter(listing), "  {}{}\n", json_case, i + 1 == kCases.size() ? "" : ",");
        }
        listing += "]\n";
        return print_listing(listing);
    }
    case Mode::ListDeath: {
        std::string listing;
        for (const auto &test : kCases) {
            if (test.is_death && !test.should_skip) {
                fmt::format_to(std::back_inserter(listing), "{}\n", test.name);
            }
        }
        return print_listing(listing);
    }
    case Mode::ListBenches: {
        std::string listing;
        for (const auto &t : kCases)
            if (t.is_benchmark || t.is_jitter)
                fmt::format_to(std::back_inserter(listing), "{}\n", t.name);
        return print_listing(listing);
    }
    case Mode::ListSelected:
    case Mode::Execute: break;
    }

    const auto selection               = gentest::runner::select_cases(kCases, opt);
    const bool machine_measured_report = is_machine_measured_report(opt);

    // A filtered-out discovery entry has an empty selection even when its name exists.
    const bool empty_selection = selection.status == SelectionStatus::ZeroSelected ||
                                 selection.status == SelectionStatus::DeathExcludedAll ||
                                 selection.status == SelectionStatus::ExactRunExcluded;
    if (opt.fail_on_empty && empty_selection) {
        return fail_before_execution(opt, fmt::format("No cases selected (--kind={}, --filter={}); --fail-on-empty is enabled{}",
                                                      kind_to_string(opt.kind), opt.filter_pat ? opt.filter_pat : "*",
                                                      selection.filtered_death ? " (death tests excluded; use --include-death)" : ""));
    }

    switch (selection.status) {
    case SelectionStatus::Ok: break;
    case SelectionStatus::RegistrationTypeMismatch:
        if (opt.death_test_marker)
            return fail_before_execution(opt, fmt::format("Case '{}' requires the death attribute to run under supervision", opt.run_name));
        return fail_before_execution(opt, fmt::format("Ordinary CTest entry '{}' now names a death test", opt.run_name));
    case SelectionStatus::CaseNotFound:
        return fail_before_execution(opt, fmt::format("Case not found: {}", opt.run_name), kExitCaseNotFound);
    case SelectionStatus::KindMismatch:
        return fail_before_execution(
            opt, fmt::format("Case '{}' does not match --kind={}", opt.run_name, gentest::runner::kind_to_string(opt.kind)));
    case SelectionStatus::Ambiguous: {
        std::string message = fmt::format("Case name is ambiguous: {}\nMatches:", opt.run_name);
        for (auto idx : selection.ambiguous_matches)
            message += fmt::format("\n  {}", kCases[idx].name);
        return fail_before_execution(opt, message);
    }
    case SelectionStatus::FilterNoBenchMatch:
        return fail_before_execution(
            opt, fmt::format("benchmark filter matched 0 benchmarks: {}\nhint: use --list-benches to see available names", opt.filter_pat));
    case SelectionStatus::FilterNoJitterMatch:
        return fail_before_execution(
            opt,
            fmt::format("jitter filter matched 0 jitter benchmarks: {}\nhint: use --list-benches to see available names", opt.filter_pat));
    case SelectionStatus::ExactRunExcluded:
    case SelectionStatus::ZeroSelected: {
        if (opt.mode == Mode::ListSelected)
            return 0;

        const bool excluded = selection.status == SelectionStatus::ExactRunExcluded;
        if (excluded)
            fmt::print(stderr, "[ SKIP ] {} :: excluded by case selection\n", opt.run_name);

        bool report_printed = true;
        if (machine_measured_report) {
            if (opt.kind == KindFilter::Test)
                return reject_machine_measured_report_unmeasured_selection(opt);
            report_printed = print_empty_machine_measured_report(opt, opt.kind != KindFilter::Jitter, opt.kind != KindFilter::Bench);
        } else if (!excluded) {
            switch (opt.kind) {
            case KindFilter::Test: fmt::print("Executed 0 test(s).\n"); break;
            case KindFilter::Bench: fmt::print("Executed 0 benchmark(s).\n"); break;
            case KindFilter::Jitter: fmt::print("Executed 0 jitter benchmark(s).\n"); break;
            case KindFilter::All: fmt::print("Executed 0 case(s).\n"); break;
            }
        }

        // A report write failure takes precedence over a discovery skip.
        if (const int rc = write_empty_execution_reports(opt); rc != 0)
            return rc;
        if (!report_printed)
            return 1;
        return excluded ? opt.skip_return_code : 0;
    }
    case SelectionStatus::DeathExcludedRun:
        return fail_before_execution(opt, fmt::format("Case '{}' is a death test; rerun with --include-death", opt.run_name));
    case SelectionStatus::DeathExcludedAll:
        if (opt.mode == Mode::ListSelected)
            return 0;
        if (machine_measured_report) {
            CliOptions death_included_opt       = opt;
            death_included_opt.include_death    = true;
            const auto death_included_selection = gentest::runner::select_cases(kCases, death_included_opt);
            const bool death_selection_is_measured_only =
                death_included_selection.status == SelectionStatus::Ok && death_included_selection.test_idxs.empty() &&
                (!death_included_selection.bench_idxs.empty() || !death_included_selection.jitter_idxs.empty());
            if (!death_selection_is_measured_only) {
                return reject_machine_measured_report_unmeasured_selection(opt);
            }
            fmt::print(stderr, "Note: excluded {} death test(s). Use --include-death to run them.\n", selection.filtered_death);
            const bool report_printed = print_empty_machine_measured_report(opt, !death_included_selection.bench_idxs.empty(),
                                                                            !death_included_selection.jitter_idxs.empty());
            const int  rc             = write_empty_execution_reports(opt);
            return report_printed ? rc : 1;
        }
        fmt::print("Executed 0 case(s). (death tests excluded; use --include-death)\n");
        return write_empty_execution_reports(opt);
    }

    // Use the execution selector, but stop before fixture construction, report
    // handling, shuffle or execution-only notices. stdout remains names only.
    if (opt.mode == Mode::ListSelected) {
        std::string listing;
        for (const auto index : selection.idxs)
            fmt::format_to(std::back_inserter(listing), "{}\n", kCases[index].name);
        return print_listing(listing);
    }

    if (machine_measured_report && !selection.test_idxs.empty()) {
        return reject_machine_measured_report_unmeasured_selection(opt);
    }

    if (opt.death_test_marker && (selection.idxs.size() != 1 || !kCases[selection.idxs.front()].is_death)) {
        return fail_before_execution(opt, "error: death-test protocol requires exactly one death test");
    }

    if (selection.filtered_death > 0) {
        fmt::print(machine_measured_report ? stderr : stdout, "Note: excluded {} death test(s). Use --include-death to run them.\n",
                   selection.filtered_death);
    }

    return run_execution(kCases, opt, selection);
}

} // namespace gentest::runner
