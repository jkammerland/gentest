#include "runner_json.h"
#include "runner_measured_report.h"
#include "runner_measured_report_data.h"
#include "runner_output.h"
#include "runner_text.h"

#include <cstddef>
#include <fmt/format.h>
#include <initializer_list>
#include <iterator>
#include <locale>
#include <ostream>
#include <span>
#include <sstream>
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

void print_table_report(std::ostream &out, std::span<const ReportTable> tables) {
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
            out << "\n";
        }
        out << table_data.title << "\n";
        for (const auto &warning : table_data.warnings) {
            out << "WARNING: " << warning << "\n";
        }
        out << table << "\n";
    }
}

void print_markdown_report(std::ostream &out, std::span<const ReportTable> tables) {
    for (std::size_t table_idx = 0; table_idx < tables.size(); ++table_idx) {
        const auto &table = tables[table_idx];
        if (table_idx != 0) {
            out << "\n";
        }
        out << "## " << escape_markdown_cell(table.title) << "\n\n";
        for (const auto &warning : table.warnings) {
            out << "> **Warning:** " << escape_markdown_cell(warning) << "\n\n";
        }
        out << '|';
        for (const auto &header : table.headers) {
            out << ' ' << escape_markdown_cell(header) << " |";
        }
        out << "\n|";
        for (std::size_t col = 0; col < table.headers.size(); ++col) {
            const bool right = col < table.right_align.size() && table.right_align[col];
            out << (right ? " ---: |" : " --- |");
        }
        out << "\n";
        for (const auto &row : table.rows) {
            out << '|';
            for (const auto &cell : row) {
                out << ' ' << escape_markdown_cell(cell) << " |";
            }
            out << "\n";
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

void print_csv_record(std::ostream &out, std::initializer_list<std::string_view> cells) {
    bool first = true;
    for (std::string_view cell : cells) {
        if (!first) {
            out << ',';
        }
        first = false;
        out << escape_csv_cell(cell);
    }
    out << "\n";
}

void print_csv_report(std::ostream &out, std::span<const ReportTable> tables, std::span<const MeasuredReportIssue> issues) {
    print_csv_record(out, {"report", "table", "row", "field", "type", "value"});
    for (const auto &table : tables) {
        const auto  table_id = table.id.empty() ? table.title : table.id;
        const auto  report   = table.report.empty() ? std::string_view("measured") : std::string_view(table.report);
        std::string row_index;
        for (std::size_t row_idx = 0; row_idx < table.machine_rows.size(); ++row_idx) {
            row_index = fmt::format("{}", row_idx);
            for (const auto &field : table.machine_rows[row_idx].fields) {
                print_csv_record(out, {report, table_id, row_index, field.key, machine_kind_name(field.kind), field.value});
            }
        }
    }
    for (std::size_t issue_idx = 0; issue_idx < issues.size(); ++issue_idx) {
        const auto &issue = issues[issue_idx];
        const auto  row   = fmt::format("{}", issue_idx);
        const auto  line  = fmt::format("{}", issue.line);
        const auto  infra = issue.infrastructure ? std::string_view("true") : std::string_view("false");
        print_csv_record(out, {"measured", "issues", row, "name", "string", issue.name});
        print_csv_record(out, {"measured", "issues", row, "file", "string", issue.file});
        print_csv_record(out, {"measured", "issues", row, "line", "number", line});
        print_csv_record(out, {"measured", "issues", row, "message", "string", issue.message});
        print_csv_record(out, {"measured", "issues", row, "infrastructure", "bool", infra});
    }
}

void print_json_field_value(std::ostream &out, const MachineField &field) {
    switch (field.kind) {
    case MachineValueKind::String: out << json_string(field.value); break;
    case MachineValueKind::Number:
    case MachineValueKind::Bool: out << field.value; break;
    case MachineValueKind::Null: out << "null"; break;
    }
}

void print_json_report(std::ostream &out, std::string_view report_name, std::span<const ReportTable> tables,
                       std::span<const MeasuredReportIssue> issues) {
    out << R"({"report":)" << json_string(report_name) << R"(,"tables":[)";
    for (std::size_t table_idx = 0; table_idx < tables.size(); ++table_idx) {
        const auto &table = tables[table_idx];
        if (table_idx != 0) {
            out << ',';
        }
        const auto table_id = table.id.empty() ? std::string_view(table.title) : std::string_view(table.id);
        const auto report   = table.report.empty() ? std::string_view("measured") : std::string_view(table.report);
        out << R"({"report":)" << json_string(report) << R"(,"id":)" << json_string(table_id) << R"(,"title":)" << json_string(table.title)
            << R"(,"rows":[)";
        for (std::size_t row_idx = 0; row_idx < table.machine_rows.size(); ++row_idx) {
            if (row_idx != 0) {
                out << ',';
            }
            out << '{';
            const auto &row = table.machine_rows[row_idx];
            for (std::size_t field_idx = 0; field_idx < row.fields.size(); ++field_idx) {
                if (field_idx != 0) {
                    out << ',';
                }
                const auto &field = row.fields[field_idx];
                out << json_string(field.key) << ':';
                print_json_field_value(out, field);
            }
            out << '}';
        }
        out << "]}";
    }
    out << R"(],"issues":[)";
    for (std::size_t issue_idx = 0; issue_idx < issues.size(); ++issue_idx) {
        const auto &issue = issues[issue_idx];
        if (issue_idx != 0) {
            out << ',';
        }
        out << R"({"name":)" << json_string(issue.name) << R"(,"file":)" << json_string(issue.file) << R"(,"line":)" << issue.line
            << R"(,"message":)" << json_string(issue.message) << R"(,"infrastructure":)" << (issue.infrastructure ? "true" : "false")
            << "}";
    }
    out << "]}\n";
}

bool print_report(std::string_view report_name, std::span<const ReportTable> tables, MeasuredReportFormat format,
                  std::span<const MeasuredReportIssue> issues = {}) {
    // Format away from std::cout, whose flags and locale a case may have changed.
    std::ostringstream out;
    out.imbue(std::locale::classic());
    switch (format) {
    case MeasuredReportFormat::Table: print_table_report(out, tables); break;
    case MeasuredReportFormat::Markdown: print_markdown_report(out, tables); break;
    case MeasuredReportFormat::Csv: print_csv_report(out, tables, issues); break;
    case MeasuredReportFormat::Json: print_json_report(out, report_name, tables, issues); break;
    }
    return write_stdout(out.str());
}

} // namespace

bool print_bench_report(std::span<const BenchReportRow> rows, const CliOptions &opt) {
    auto tables = measured::build_bench_report_tables(rows, opt);
    return print_report("bench", tables, opt.measured_report_format);
}

bool print_jitter_report(std::span<const JitterReportRow> rows, const CliOptions &opt) {
    auto tables = measured::build_jitter_report_tables(rows, opt);
    return print_report("jitter", tables, opt.measured_report_format);
}

bool print_measured_report(std::span<const BenchReportRow> bench_rows, std::span<const JitterReportRow> jitter_rows, const CliOptions &opt,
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
    return print_report(report_name, tables, opt.measured_report_format, issues);
}

} // namespace gentest::runner
