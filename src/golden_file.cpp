#include "gentest/golden_file.h"

#include "gentest/detail/runtime_support.h"
#include "golden_file_internal.h"
#include "runner_paths.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <fstream>
#include <random>
#include <stdexcept>
#include <string>
#include <system_error>

namespace gentest {
namespace {

namespace fs = std::filesystem;

auto displayPath(const fs::path &path) -> std::string {
    std::error_code error;
    const auto      absolute = fs::absolute(path, error);
    return fmt::format("{:?}", runner::reportPathText(error ? path : absolute));
}

void requireRegularFile(const fs::path &path, std::string_view role) {
    const auto status = fs::status(path);
    if (!fs::exists(status))
        throw std::runtime_error(fmt::format("{} file is missing", role));
    if (!fs::is_regular_file(status))
        throw std::runtime_error(fmt::format("{} path must be a regular file", role));
}

auto readFile(const fs::path &path, std::string_view role) -> std::string {
    requireRegularFile(path, role);
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error(fmt::format("cannot open {} file", role));

    std::string            contents;
    std::array<char, 8192> buffer;
    while (input) {
        input.read(buffer.data(), static_cast<std::streamsize>(buffer.size()));
        contents.append(buffer.data(), static_cast<std::size_t>(input.gcount()));
    }
    if (input.bad() || !input.eof())
        throw std::runtime_error(fmt::format("cannot read {} file", role));
    return contents;
}

auto changedLine(std::string_view bytes, std::size_t line_start, std::size_t offset) -> std::string {
    if (line_start == bytes.size())
        return "<end of file>";

    // Keep the mismatch visible even when the file contains very long lines.
    constexpr std::size_t before  = 32;
    constexpr std::size_t after   = 64;
    const auto            newline = bytes.find('\n', offset);
    const auto            end     = newline == std::string_view::npos ? bytes.size() : newline + 1;
    const auto            start   = offset - (std::min)(offset - line_start, before);
    const auto            stop    = offset + (std::min)(end - offset, after);
    return fmt::format("{}{:?}{}", start == line_start ? "" : "...", bytes.substr(start, stop - start), stop == end ? "" : "...");
}

auto describeDifference(std::string_view actual, std::string_view baseline) -> std::string {
    const auto offset     = static_cast<std::size_t>(std::ranges::mismatch(baseline, actual).in1 - baseline.begin());
    const auto prefix     = baseline.substr(0, offset);
    const auto newline    = prefix.rfind('\n');
    const auto line_start = newline == std::string_view::npos ? 0 : newline + 1;
    const auto line       = std::ranges::count(prefix, '\n') + 1;

    return fmt::format("first difference at line {}, column {} (byte {})\n- baseline {}\n+ actual   {}", line, offset - line_start + 1,
                       offset, changedLine(baseline, line_start, offset), changedLine(actual, line_start, offset));
}

auto makeApprovalDirectory(const fs::path &parent) -> fs::path {
    // A sibling directory gives each approval a unique staging path and keeps
    // the final rename on the same filesystem as the baseline.
    std::random_device random;
    for (int attempt = 0; attempt < 32; ++attempt) {
        const auto directory = parent / fmt::format(".gentest-golden-{:x}-{:x}", random(), random());
        if (fs::create_directory(directory))
            return directory;
    }
    throw fs::filesystem_error("create approval staging directory", parent, std::make_error_code(std::errc::file_exists));
}

struct ApprovalStaging {
    fs::path directory;

    ~ApprovalStaging() {
        std::error_code ignored;
        fs::remove_all(directory, ignored);
    }
};

} // namespace

void expect_golden_file(const fs::path &actual, const fs::path &baseline, const std::source_location &location) {
    detail::require_owner_context("assertion/expectation called");
    std::string diagnostic;
    try {
        const auto produced = readFile(actual, "actual");
        const auto expected = readFile(baseline, "baseline");
        if (produced == expected)
            return;

        diagnostic = fmt::format("golden file differs from baseline\n{}", describeDifference(produced, expected));
    } catch (const std::exception &error) { diagnostic = error.what(); }
    detail::record_failure(detail::format_failure_text("EXPECT_GOLDEN_FILE", location, "{}\nactual file: {}\nbaseline file: {}", diagnostic,
                                                       displayPath(actual), displayPath(baseline)),
                           location);
}

auto runner::approveGoldenFile(std::string_view actual_arg, std::string_view baseline_arg, bool utf8_paths) -> int {
    try {
        const auto actual   = argumentPath(actual_arg, utf8_paths);
        const auto baseline = fs::absolute(argumentPath(baseline_arg, utf8_paths));
        requireRegularFile(actual, "actual");

        const auto status = fs::symlink_status(baseline);
        if (fs::exists(status) && !fs::is_regular_file(status))
            throw std::runtime_error("baseline must be a regular file or a new file");

        const ApprovalStaging staging{makeApprovalDirectory(baseline.parent_path())};
        const auto            candidate = staging.directory / "candidate";
        fs::copy_file(actual, candidate);
#ifndef _WIN32
        if (fs::is_regular_file(status))
            fs::permissions(candidate, status.permissions());
#endif
        fs::rename(candidate, baseline);
        fmt::print("Approved golden file {}\n", displayPath(baseline));
        return 0;
    } catch (const std::exception &error) {
        fmt::print(stderr, "error: golden file approval failed: {}\nactual file: {:?}\nbaseline file: {:?}\n", error.what(), actual_arg,
                   baseline_arg);
        return 1;
    }
}

} // namespace gentest
