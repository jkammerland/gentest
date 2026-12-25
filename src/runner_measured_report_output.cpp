#include "runner_json.h"
#include "runner_measured_report.h"
#include "runner_measured_report_data.h"
#include "runner_text.h"

#include <cstddef>
#include <fmt/format.h>
#include <initializer_list>
#include <iostream>
#include <iterator>
#include <span>
#include <string>
#include <string_view>
#include <tabulate/table.hpp>
#include <vector>

namespace gentest::runner {
namespace {

using measured::MachineField;
using measured::MachineValueKind;
using measured::ReportTable;
using tabulate::FontAlign;
using tabulate::Table;
using Row_t = Table::Row_t;

std::string escape_markdown_cell(std::string_view value) {
    fmt::memory_buffer out;
    out.reserve(value.size());
    for (char ch : value) {
        switch (ch) {
        case '\\': fmt::format_to(std::back_inserter(out), "\\\\"); break;
        case '|': fmt::format_to(std::back_inserter(out), "\\|"); break;
        // Markdown passes tags through, so templ<int> would render as templ.
        case '&': fmt::format_to(std::back_inserter(out), "&amp;"); break;
        case '<': fmt::format_to(std::back_inserter(out), "&lt;"); break;
        case '>': fmt::format_to(std::back_inserter(out), "&gt;"); break;
        case '\n': fmt::format_to(std::back_inserter(out), "<br>"); break;
        case '\r': break;
        default: out.push_back(ch); break;
        }
    }
    return fmt::to_string(out);
}

std::string escape_csv_cell(std::string_view text) {
    const std::string value = repair_utf8(text);
    const bool        quote =
        value.find_first_of(",\"\n\r") != std::string::npos || (!value.empty() && (value.front() == ' ' || value.back() == ' '));
    if (!quote) {
        return value;
    }
    fmt::memory_buffer out;
    out.push_back('"');
    for (char ch : value) {
        if (ch == '"') {
            out.push_back('"');
        }
        out.push_back(ch);
    }
    out.push_back('"');
    return fmt::to_string(out);
}

void print_table_report(std::span<const ReportTable> tables) {
    for (std::size_t table_idx = 0; table_idx < tables.size(); ++table_idx) {
        const auto &table_data = tables[table_idx];
        Table       table;
        table.add_row(Row_t(table_data.headers.begin(), table_data.headers.end()));
        table[0].format().font_align(FontAlign::center);
        for (std::size_t col = 0; col < table_data.right_align.size(); ++col) {
            if (table_data.right_align[col]) {
                table.column(col).format().font_align(FontAlign::right);
            }
        }
        for (const auto &row : table_data.rows) {
            table.add_row(Row_t(row.begin(), row.end()));
        }
        if (table_idx != 0) {
            std::cout << "\n";
        }
        std::cout << table_data.title << "\n";
        for (const auto &warning : table_data.warnings) {
            std::cout << "WARNING: " << warning << "\n";
        }
        std::cout << table << "\n";
    }
}

void print_markdown_report(std::span<const ReportTable> tables) {
    for (std::size_t table_idx = 0; table_idx < tables.size(); ++table_idx) {
        const auto &table = tables[table_idx];
        if (table_idx != 0) {
            std::cout << "\n";
        }
        std::cout << "## " << escape_markdown_cell(table.title) << "\n\n";
        for (const auto &warning : table.warnings) {
            std::cout << "> **Warning:** " << escape_markdown_cell(warning) << "\n\n";
        }
        std::cout << '|';
        for (const auto &header : table.headers) {
            std::cout << ' ' << escape_markdown_cell(header) << " |";
        }
        std::cout << "\n|";
        for (std::size_t col = 0; col < table.headers.size(); ++col) {
            const bool right = col < table.right_align.size() && table.right_align[col];
            std::cout << (right ? " ---: |" : " --- |");
        }
        std::cout << "\n";
        for (const auto &row : table.rows) {
            std::cout << '|';
            for (const auto &cell : row) {
                std::cout << ' ' << escape_markdown_cell(cell) << " |";
            }
            std::cout << "\n";
        }
    }
}

std::string_view machine_kind_name(MachineValueKind kind) {
    switch (kind) {
    case MachineValueKind::String: return "string";
    case MachineValueKind::Number: return "number";
    case MachineValueKind::Bool: return "bool";
    case MachineValueKind::Null: return "null";
    }
    return "string";
}

void print_csv_record(std::initializer_list<std::string_view> cells) {
    bool first = true;
    for (std::string_view cell : cells) {
        if (!first) {
            std::cout << ',';
        }
        first = false;
        std::cout << escape_csv_cell(cell);
    }
    std::cout << "\n";
}

void print_csv_report(std::span<const ReportTable> tables, std::span<const MeasuredReportIssue> issues) {
    print_csv_record({"report", "table", "row", "field", "type", "value"});
    for (const auto &table : tables) {
        const auto  table_id = table.id.empty() ? table.title : table.id;
        const auto  report   = table.report.empty() ? std::string_view("measured") : std::string_view(table.report);
        std::string row_index;
        for (std::size_t row_idx = 0; row_idx < table.machine_rows.size(); ++row_idx) {
            row_index = fmt::format("{}", row_idx);
            for (const auto &field : table.machine_rows[row_idx].fields) {
                print_csv_record({report, table_id, row_index, field.key, machine_kind_name(field.kind), field.value});
            }
        }
    }
    for (std::size_t issue_idx = 0; issue_idx < issues.size(); ++issue_idx) {
        const auto &issue = issues[issue_idx];
        const auto  row   = fmt::format("{}", issue_idx);
        const auto  line  = fmt::format("{}", issue.line);
        const auto  infra = issue.infrastructure ? std::string_view("true") : std::string_view("false");
        print_csv_record({"measured", "issues", row, "name", "string", issue.name});
        print_csv_record({"measured", "issues", row, "file", "string", issue.file});
        print_csv_record({"measured", "issues", row, "line", "number", line});
        print_csv_record({"measured", "issues", row, "message", "string", issue.message});
        print_csv_record({"measured", "issues", row, "infrastructure", "bool", infra});
    }
}

void print_json_field_value(const MachineField &field) {
    switch (field.kind) {
    case MachineValueKind::String: std::cout << json_string(field.value); break;
    case MachineValueKind::Number:
    case MachineValueKind::Bool: std::cout << field.value; break;
    case MachineValueKind::Null: std::cout << "null"; break;
    }
}

void print_json_report(std::string_view report_name, std::span<const ReportTable> tables, std::span<const MeasuredReportIssue> issues) {
    std::cout << R"({"report":)" << json_string(report_name) << R"(,"tables":[)";
    for (std::size_t table_idx = 0; table_idx < tables.size(); ++table_idx) {
        const auto &table = tables[table_idx];
        if (table_idx != 0) {
            std::cout << ',';
        }
        const auto table_id = table.id.empty() ? std::string_view(table.title) : std::string_view(table.id);
        const auto report   = table.report.empty() ? std::string_view("measured") : std::string_view(table.report);
        std::cout << R"({"report":)" << json_string(report) << R"(,"id":)" << json_string(table_id) << R"(,"title":)"
                  << json_string(table.title) << R"(,"rows":[)";
        for (std::size_t row_idx = 0; row_idx < table.machine_rows.size(); ++row_idx) {
            if (row_idx != 0) {
                std::cout << ',';
            }
            std::cout << '{';
            const auto &row = table.machine_rows[row_idx];
            for (std::size_t field_idx = 0; field_idx < row.fields.size(); ++field_idx) {
                if (field_idx != 0) {
                    std::cout << ',';
                }
                const auto &field = row.fields[field_idx];
                std::cout << json_string(field.key) << ':';
                print_json_field_value(field);
            }
            std::cout << '}';
        }
        std::cout << "]}";
    }
    std::cout << R"(],"issues":[)";
    for (std::size_t issue_idx = 0; issue_idx < issues.size(); ++issue_idx) {
        const auto &issue = issues[issue_idx];
        if (issue_idx != 0) {
            std::cout << ',';
        }
        std::cout << R"({"name":)" << json_string(issue.name) << R"(,"file":)" << json_string(issue.file) << R"(,"line":)" << issue.line
                  << R"(,"message":)" << json_string(issue.message) << R"(,"infrastructure":)" << (issue.infrastructure ? "true" : "false")
                  << "}";
    }
    std::cout << "]}\n";
}

void print_report(std::string_view report_name, std::span<const ReportTable> tables, MeasuredReportFormat format,
                  std::span<const MeasuredReportIssue> issues = {}) {
    switch (format) {
    case MeasuredReportFormat::Table: print_table_report(tables); break;
    case MeasuredReportFormat::Markdown: print_markdown_report(tables); break;
    case MeasuredReportFormat::Csv: print_csv_report(tables, issues); break;
    case MeasuredReportFormat::Json: print_json_report(report_name, tables, issues); break;
    }
}

} // namespace

void print_bench_report(std::span<const BenchReportRow> rows, const CliOptions &opt) {
    auto tables = measured::build_bench_report_tables(rows, opt);
    print_report("bench", tables, opt.measured_report_format);
}

void print_jitter_report(std::span<const JitterReportRow> rows, const CliOptions &opt) {
    auto tables = measured::build_jitter_report_tables(rows, opt);
    print_report("jitter", tables, opt.measured_report_format);
}

void print_measured_report(std::span<const BenchReportRow> bench_rows, std::span<const JitterReportRow> jitter_rows, const CliOptions &opt,
                           std::span<const MeasuredReportIssue> issues, bool include_bench_report, bool include_jitter_report) {
    include_bench_report  = include_bench_report || !bench_rows.empty();
    include_jitter_report = include_jitter_report || !jitter_rows.empty();

    std::vector<ReportTable> tables;
    if (include_bench_report) {
        auto bench_tables = measured::build_bench_report_tables(bench_rows, opt);
        tables.insert(tables.end(), std::make_move_iterator(bench_tables.begin()), std::make_move_iterator(bench_tables.end()));
    }
    if (include_jitter_report) {
        auto jitter_tables = measured::build_jitter_report_tables(jitter_rows, opt);
        tables.insert(tables.end(), std::make_move_iterator(jitter_tables.begin()), std::make_move_iterator(jitter_tables.end()));
    }

    std::string_view report_name = "measured";
    if (include_bench_report && !include_jitter_report) {
        report_name = "bench";
    } else if (!include_bench_report && include_jitter_report) {
        report_name = "jitter";
    }
    print_report(report_name, tables, opt.measured_report_format, issues);
}

} // namespace gentest::runner
