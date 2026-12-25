#pragma once

#include "gentest/runner.h"
#include "recording_internal.h"
#include "runner_paths.h"
#include "runner_result_model.h"

#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace gentest::runner {

struct ReportItem {
    std::shared_ptr<gentest::detail::RecordingTarget> recording;
    std::map<std::string, PropertyValue, std::less<>> properties;
    std::string                                       record_index;
    std::string                                       suite;
    std::string                                       name;
    double                                            time_s  = 0.0;
    bool                                              skipped = false;
    std::string                                       skip_reason;
    Outcome                                           outcome = Outcome::Pass;
    std::vector<std::string>                          failures;
    std::vector<std::string>                          logs;
    std::vector<std::string>                          timeline;
    std::vector<std::string>                          tags;
    std::vector<std::string>                          requirements;
    std::vector<ReportAttachment>                     attachments;
    // Wall-clock end of the case in Unix milliseconds; 0 when it was not recorded.
    std::int64_t stop_unix_ms = 0;
};

struct FailureSummary {
    std::string              name;
    std::string              file;
    unsigned                 line = 0;
    std::vector<std::string> issues;
};

struct GitHubAnnotation {
    std::string file;
    unsigned    line = 0;
    std::string title;
    std::string message;
};

struct RunAccumulator {
    std::vector<ReportItem>       report_items;
    std::vector<FailureSummary>   failure_items;
    std::vector<std::string>      infra_errors;
    std::vector<GitHubAnnotation> github_annotations;
    // Starts the name of every report file this run writes; see report_token().
    std::string report_token;
};

// A random version-4 UUID.
std::string random_uuid();
// The run's report token, a random UUID made on first use. Report files whose names
// start with it cannot collide with another run's, even in a shared directory.
const std::string &report_token(RunAccumulator &acc);

struct ReportConfig {
    const char *junit_path = nullptr;
    const char *allure_dir = nullptr;
    // The program's argv[0], when known. Allure results are named after it, so tests of the
    // same name in different programs stay apart in a shared report.
    const char *executable  = nullptr;
    const char *records_dir = nullptr;
    bool        utf8_paths  = false;
    // Relative report paths start here, even after a case has changed the working directory.
    // Empty means the working directory at the time of writing.
    std::filesystem::path start_directory = {};

    std::filesystem::path report_path(const char *argument) const { return start_directory / argumentPath(argument, utf8_paths); }
};

void prepare_record_reports(RunAccumulator &acc, const gentest::detail::RecordingSession &session, const ReportConfig &cfg);

void record_failure_summary(RunAccumulator &acc, std::string_view name, std::vector<std::string> issues, std::string_view file = {},
                            unsigned line = 0);
void record_runner_level_failure(RunAccumulator &acc, std::string_view name, std::string message);
void record_case_result(RunAccumulator &acc, const gentest::Case &test, CaseResult result, bool include_report_item);
void add_error_annotation(RunAccumulator &acc, std::string_view file, unsigned line, std::string_view title, std::string_view message);
void emit_github_annotations(const RunAccumulator &acc, FILE *stream = stdout);
bool write_reports(RunAccumulator &acc, const ReportConfig &cfg);

} // namespace gentest::runner
