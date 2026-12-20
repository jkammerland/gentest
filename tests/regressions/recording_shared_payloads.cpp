#include "../../src/runner_reporting.h"

#include <algorithm>
#include <cstddef>
#include <exception>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>

namespace {
void expect(bool condition, const char *message) {
    if (!condition)
        throw std::runtime_error(message);
}

const gentest::runner::ReportAttachment &attachment(const gentest::runner::ReportItem &item, std::string_view name) {
    const auto it = std::ranges::find(item.attachments, name, &gentest::runner::ReportAttachment::name);
    expect(it != item.attachments.end(), "missing recording attachment");
    expect(it->contents != nullptr, "missing attachment payload");
    return *it;
}

void check_scope_inheritance() {
    gentest::detail::RecordingRunScope scope(true);
    auto                              &session                 = *scope.session;
    session.run.properties["level"]                            = "run";
    session.suites[""].properties["root"]                      = true;
    session.suites["suite1"].properties["unrelated"]           = true;
    session.suites["suite10"].properties["level"]              = "parent";
    session.suites["suite10::child"].properties["level"]       = "child";
    session.suites["suite10::child/inner"].properties["exact"] = true;

    const gentest::Case test{.name = "test", .suite = "suite10::child/inner"};
    auto                recording                   = gentest::detail::make_case_recording(test);
    recording->occurrence->data.properties["exact"] = false;
    gentest::runner::RunAccumulator acc;
    acc.report_items.push_back({.recording = std::move(recording)});
    gentest::runner::prepare_record_reports(acc, session, {.allure_dir = "unused-allure-path"});

    expect(acc.infra_errors.empty(), "preparing inherited properties failed");
    const auto &item = acc.report_items.front();
    expect(item.properties.size() == 3 && !item.properties.contains("unrelated"), "matched a partial ancestor name");
    expect(std::get<bool>(item.properties.at("root").value), "missing root scope");
    expect(std::get<std::string>(item.properties.at("level").value) == "child", "the closest ancestor should win");
    expect(!std::get<bool>(item.properties.at("exact").value), "case properties should override suite properties");

    const auto &index  = *attachment(item, "runtime record index").contents;
    std::size_t offset = 0;
    for (const auto *name : {"", "suite10", "suite10::child", "suite10::child/inner"}) {
        const auto marker = std::string(R"("scope":"suite","name":")") + name + '"';
        const auto pos    = index.find(marker, offset);
        expect(pos != std::string::npos, "missing or out-of-order suite in Allure index");
        offset = pos + marker.size();
    }
}

void check_shared_payloads() {
    constexpr std::size_t                            case_count   = 64;
    constexpr std::size_t                            payload_size = std::size_t{1024} * 1024;
    gentest::runner::RunAccumulator                  acc;
    std::weak_ptr<const std::string>                 run_payload, suite_payload, first_case_payload;
    std::weak_ptr<gentest::detail::RecordingSession> session;
    {
        gentest::detail::RecordingRunScope scope(true);
        session = scope.session;
        scope.session->run.records.push_back(
            {.name = "run", .content_type = "application/octet-stream", .bytes = std::make_shared<const std::string>(payload_size, 'r')});
        auto &suite = scope.session->suites["shared"];
        suite.records.push_back(
            {.name = "suite", .content_type = "application/octet-stream", .bytes = std::make_shared<const std::string>(payload_size, 's')});
        run_payload   = scope.session->run.records.front().bytes;
        suite_payload = suite.records.front().bytes;
        for (std::size_t i = 0; i < case_count; ++i) {
            const auto          name = "shared/case-" + std::to_string(i);
            const gentest::Case test{.name = name, .file = __FILE__, .line = __LINE__, .suite = "shared/child"};
            auto                recording = gentest::detail::make_case_recording(test);
            recording->occurrence->data.records.push_back({.name         = "case",
                                                           .content_type = "application/octet-stream",
                                                           .bytes = std::make_shared<const std::string>("case-" + std::to_string(i))});
            if (i == 0)
                first_case_payload = recording->occurrence->data.records.front().bytes;
            acc.report_items.push_back({.recording = std::move(recording), .suite = "shared/child", .name = name});
        }

        // The Allure-only path prepares attachments without publishing a records bundle.
        gentest::runner::prepare_record_reports(acc, *scope.session, {.allure_dir = "unused-allure-path"});
        expect(acc.infra_errors.empty(), "preparing recording reports failed");
        expect(acc.report_items.size() == case_count, "missing reported cases");
        for (auto &item : acc.report_items) {
            expect(item.attachments.size() == 4, "expected run, suite, case, and index attachments");
            expect(attachment(item, "run").contents == run_payload.lock(), "run payload was copied for a case");
            expect(attachment(item, "suite").contents == suite_payload.lock(), "suite payload was copied for a case");
            expect(item.record_index.empty(), "Allure-only reporting published a records bundle");
            item.recording.reset();
        }
    }

    expect(session.expired(), "report attachments retained the recording session");
    for (std::size_t i = 0; i < case_count; ++i) {
        const auto &item = acc.report_items[i];
        expect(*attachment(item, "run").contents == std::string(payload_size, 'r'), "run payload outlived its storage");
        expect(*attachment(item, "suite").contents == std::string(payload_size, 's'), "suite payload outlived its storage");
        expect(*attachment(item, "case").contents == "case-" + std::to_string(i), "case payload changed or was shared incorrectly");
        expect(!attachment(item, "runtime record index").contents->empty(), "missing scope index contents");
    }
    acc.report_items.clear();
    expect(run_payload.expired() && suite_payload.expired() && first_case_payload.expired(), "released reports retained payloads");
}
} // namespace

int main() {
    try {
        check_scope_inheritance();
        check_shared_payloads();
        return 0;
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
