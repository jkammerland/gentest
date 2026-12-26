#include "death_watchdog.h"
#include "process.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <limits>
#include <optional>
#include <random>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#else
#include <unistd.h>
#endif

namespace {
namespace fs       = std::filesystem;
using Clock        = std::chrono::steady_clock;
using Milliseconds = std::chrono::milliseconds;
using gentest::supervisor::ChildExit;

constexpr std::string_view deathUsage =
    "gentest_supervise --case NAME [--expect TEXT] [--timeout-ms N] [--inactivity-ms N] -- PROGRAM [ARG...]";
constexpr std::string_view runUsage =
    "gentest_supervise run --ready-file PATH --startup-timeout-ms N --timeout-ms N [--stop-file PATH --grace-ms N] -- PROGRAM [ARG...]";
constexpr int deadlineExitCode        = 124;
constexpr int supervisorErrorExitCode = 125;

struct Options {
    std::string                 name;
    std::string                 expected;
    std::optional<Milliseconds> timeout;
    std::optional<Milliseconds> inactivity;
    bool                        skip_missing{};
    bool                        skip_as_pass{};
    std::vector<std::string>    command;
};

auto duration(std::string_view value) -> Milliseconds {
    int count{};
    const auto [end, error] = std::from_chars(value.data(), value.data() + value.size(), count);
    if (error != std::errc{} || end != value.data() + value.size() || count <= 0)
        throw std::runtime_error("expected a positive timeout in milliseconds");
    return Milliseconds(count);
}

auto parseDeath(std::span<const std::string> args) -> Options {
    Options options;
    while (!args.empty()) {
        const auto &key = args.front();
        args            = args.subspan(1);
        if (key == "--") {
            options.command.assign(args.begin(), args.end());
            break;
        }
        if (key == "--skip-missing") {
            options.skip_missing = true;
            continue;
        }
        if (key == "--skip-as-pass") {
            options.skip_as_pass = true;
            continue;
        }
        if (args.empty())
            throw std::runtime_error(std::string(deathUsage));
        const auto &value = args.front();
        args              = args.subspan(1);
        if (key == "--case")
            options.name = value;
        else if (key == "--expect")
            options.expected = value;
        else if (key == "--timeout-ms")
            options.timeout = duration(value);
        else if (key == "--inactivity-ms")
            options.inactivity = duration(value);
        else
            throw std::runtime_error("unknown option: " + key);
    }
    if (options.name.empty() || options.command.empty())
        throw std::runtime_error(std::string(deathUsage));
    return options;
}

struct RunOptions {
    fs::path                 readyFile;
    fs::path                 stopFile;
    Milliseconds             grace{};
    Milliseconds             startupTimeout{};
    Milliseconds             timeout{};
    std::vector<std::string> command;
};

auto parseRun(std::span<const std::string> args) -> RunOptions {
    RunOptions options;
    while (!args.empty() && args.front() != "--") {
        if (args.size() < 2 || args[1] == "--")
            throw std::runtime_error(std::string(runUsage));
        const auto &key   = args[0];
        const auto &value = args[1];
        if (key == "--ready-file")
            options.readyFile = fs::path(std::u8string(value.begin(), value.end()));
        else if (key == "--stop-file") {
            if (value.empty())
                throw std::runtime_error(std::string(runUsage));
            options.stopFile = fs::path(std::u8string(value.begin(), value.end()));
        } else if (key == "--grace-ms")
            options.grace = duration(value);
        else if (key == "--startup-timeout-ms")
            options.startupTimeout = duration(value);
        else if (key == "--timeout-ms")
            options.timeout = duration(value);
        else
            throw std::runtime_error("unknown run option: " + key);
        args = args.subspan(2);
    }

    if (options.stopFile.empty() != (options.grace == Milliseconds::zero()) ||
        (!options.stopFile.empty() &&
         fs::absolute(options.stopFile).lexically_normal() == fs::absolute(options.readyFile).lexically_normal()) ||
        args.size() < 2 || args[1].empty() || options.readyFile.empty() || options.startupTimeout == Milliseconds::zero() ||
        options.timeout == Milliseconds::zero())
        throw std::runtime_error(std::string(runUsage));
    options.command.assign(args.begin() + 1, args.end());
    return options;
}

auto runCommand(const RunOptions &options) -> int {
    if (fs::exists(fs::symlink_status(options.readyFile)))
        throw std::runtime_error("Child readiness file already exists");

    if (!options.stopFile.empty() && fs::exists(fs::symlink_status(options.stopFile)))
        throw std::runtime_error("Child stop file already exists");

    // The child acknowledges readiness by creating a file. Start the work
    // deadline when the supervisor first observes it.
    bool                           ready = false;
    gentest::supervisor::Deadlines deadlines{.active = Clock::now() + options.startupTimeout};
    const auto                     observeReadiness = [&] {
        if (!ready && fs::is_regular_file(fs::symlink_status(options.readyFile))) {
            ready            = true;
            deadlines.active = Clock::now() + options.timeout;
        }
    };
    const auto validateMarkers = [&] {
        if (ready && !options.stopFile.empty() && fs::is_regular_file(fs::symlink_status(options.stopFile)) &&
            fs::equivalent(options.readyFile, options.stopFile))
            throw std::runtime_error("Readiness and stop files must be distinct");
    };

    // A cooperative stop can shorten either deadline. Readiness must never
    // restart the grace period, even if cancellation arrives during startup.
    const auto nextDeadline = [&] {
        const auto now = Clock::now();
        if (now >= deadlines.earliest())
            return deadlines.earliest();

        observeReadiness();
        validateMarkers();
        if (!options.stopFile.empty() && deadlines.stop == Clock::time_point::max() &&
            fs::is_regular_file(fs::symlink_status(options.stopFile)))
            deadlines.stop = now + options.grace;
        return deadlines.earliest();
    };
    const auto pollInterval = std::clamp(std::min(options.startupTimeout, options.timeout) / 4, Milliseconds(1), Milliseconds(10));
    const auto child        = gentest::supervisor::runChild(options.command, {}, nextDeadline, pollInterval);
    if (child.exit == ChildExit::timedOut) {
        if (deadlines.stop <= deadlines.active)
            std::cerr << "Child exceeded stop grace period\n";
        else
            std::cerr << (ready ? "Child timed out after readiness\n" : "Child timed out waiting for readiness\n");
        return deadlineExitCode;
    }

    // A short-lived child can create the file and exit between polls.
    observeReadiness();
    validateMarkers();
    if (ready && child.exit == ChildExit::exited && child.status == 0)
        return 0;
    std::cerr << (child.exit == ChildExit::signaled ? "Child terminated by signal " : "Child exited with status ") << child.status;
    if (!ready)
        std::cerr << " before readiness";
    std::cerr << '\n';
    return 1;
}

class TemporaryDirectory {
  public:
    TemporaryDirectory() {
#if defined(_WIN32)
        auto base = fs::temp_directory_path();
        auto size = GetEnvironmentVariableW(L"TEST_TMPDIR", nullptr, 0);
        if (size) {
            std::wstring value(size, L'\0');
            const auto   length = GetEnvironmentVariableW(L"TEST_TMPDIR", value.data(), size);
            if (!length || length >= size)
                throw std::runtime_error("cannot read TEST_TMPDIR");
            value.resize(length);
            base = fs::absolute(value);
        }
        std::random_device random;
        for (int i = 0; i < 32; ++i) {
            path = base / ("gentest-death-" + std::to_string(random()) + "-" + std::to_string(random()));
            if (fs::create_directory(path))
                return;
        }
        throw std::runtime_error("cannot create temporary death-test directory");
#else
        const char *test_dir = std::getenv("TEST_TMPDIR");
        const auto  base     = test_dir && *test_dir ? fs::absolute(test_dir) : fs::temp_directory_path();
        auto        name     = (base / "gentest-death-XXXXXX").string();
        if (!::mkdtemp(name.data()))
            throw std::system_error(errno, std::generic_category(), "create death-test directory");
        path = std::move(name);
#endif
    }
    ~TemporaryDirectory() {
        std::error_code ignored;
        fs::remove_all(path, ignored);
    }
    TemporaryDirectory(const TemporaryDirectory &)            = delete;
    TemporaryDirectory &operator=(const TemporaryDirectory &) = delete;
    fs::path            path;
};

auto readFile(const fs::path &path) -> std::string {
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot read death-test result");
    return {std::istreambuf_iterator<char>(input), {}};
}

// Search all output, including matches spanning a read boundary. Keep only the
// overlapping bytes in memory even when the child writes a very large log.
auto contains(const fs::path &path, std::string_view needle) -> bool {
    if (needle.empty())
        return true;
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot open death-test output");
    std::array<char, 16384> buffer;
    std::string             window;
    for (;;) {
        input.read(buffer.data(), buffer.size());
        window.append(buffer.data(), static_cast<std::size_t>(input.gcount()));
        if (input.bad())
            throw std::runtime_error("cannot read death-test output");
        if (window.find(needle) != window.npos)
            return true;
        if (input.eof())
            return false;
        if (window.size() >= needle.size())
            window.erase(0, window.size() - needle.size() + 1);
    }
}

void printOutput(const fs::path &path) {
    std::ifstream log(path, std::ios::binary);
    if (log && log.peek() != std::ifstream::traits_type::eof())
        std::cerr << log.rdbuf();
}

// A child stopped at a deadline can have logged without bound. The end of its
// output shows what it was doing.
void printLastOutput(const fs::path &path) {
    constexpr std::streamoff limit = 65536;
    std::ifstream            log(path, std::ios::binary | std::ios::ate);
    const auto               size = static_cast<std::streamoff>(log.tellg());
    if (size <= 0)
        return;
    if (size > limit)
        std::cerr << "[first " << size - limit << " bytes of output omitted]\n";
    // A descendant can still append to the file while we read it.
    const auto count = std::min(size, limit);
    log.seekg(size - count);
    std::string tail(static_cast<std::size_t>(count), '\0');
    log.read(tail.data(), count);
    std::cerr.write(tail.data(), log.gcount());
}

auto runDeath(Options options) -> int {
    TemporaryDirectory tmp;
    const auto         marker      = tmp.path / "body";
    const auto         output      = tmp.path / "output";
    const auto         marker_utf8 = marker.u8string();
    options.command.emplace_back("--include-death");
    options.command.push_back("--run=" + options.name);
    options.command.emplace_back("--gentest-death-marker=" + std::string(marker_utf8.begin(), marker_utf8.end()));
    options.command.emplace_back("--skip-return-code=77");

#if defined(_WIN32)
    // A narrow child main can lose characters when converting the original
    // UTF-16 command line to its ANSI code page.
    options.command.emplace_back("--gentest-death-wide");
#endif
    std::optional<gentest::detail::DeathWatchdog> watchdog;
    if (options.inactivity) {
        watchdog.emplace(tmp.path / "body.watchdog", *options.inactivity);
        options.command.emplace_back("--gentest-death-watchdog");
    }

    const auto deadline     = options.timeout ? Clock::now() + *options.timeout : Clock::time_point::max();
    const auto nextDeadline = [&] {
        if (watchdog)
            watchdog->check();
        return deadline;
    };
    const auto shortest     = std::min(options.timeout.value_or(Milliseconds(40)), options.inactivity.value_or(Milliseconds(40)));
    const auto pollInterval = std::clamp(shortest / 4, Milliseconds(1), Milliseconds(10));
    gentest::supervisor::ChildResult child;
    try {
        child = gentest::supervisor::runChild(options.command, output, nextDeadline, pollInterval);
        // The death test's hard limit also covers retiring its process tree.
        if (child.exit == ChildExit::timedOut || Clock::now() >= deadline)
            throw std::runtime_error("Death test timed out: " + options.name);
        // Drain progress published immediately before death. The selected body can end with an active subject.
        if (watchdog)
            watchdog->finish();
    } catch (const std::system_error &e) {
        throw std::runtime_error(std::string("Death test process could not execute: ") + e.what());
    } catch (const std::exception &e) {
        // runChild() has stopped the process tree, so the output is complete.
        std::cerr << e.what() << '\n';
        printLastOutput(output);
        return 1;
    }

    const auto phase     = fs::exists(marker) ? readFile(marker) : std::string{};
    const bool entered   = phase == options.name;
    const bool completed = phase.starts_with(options.name + "\ncompleted");
    const auto fail      = [&](const std::string &reason) {
        std::cerr << reason << "\n";
        printOutput(output);
        return 1;
    };

    // A pending missing call is excused only by a skip confirmed by the runner.
    const bool skipped = child.status == 77 && phase == options.name + "\nskipped";
    const auto failure = tmp.path / "body.failure";
    const auto pending = tmp.path / "body.pending";
    const bool failed  = fs::exists(failure);
    if (failed || (!skipped && fs::exists(pending))) {
        printOutput(failed ? failure : pending);
        if (completed)
            std::cerr << "Death test body completed without the expected termination.\n";
        return fail("Death test reported a normal test failure.");
    }
    const bool missing = phase == options.name + "\nmissing";
    if (missing && !options.skip_missing)
        return fail("Death test case not found: " + options.name);
    if (missing || skipped) {
        std::cout << "[ SKIP ] " << options.name << (missing ? " is not present in this build\n" : "\n");
        return options.skip_as_pass ? 0 : 77;
    }
    if (child.exit == ChildExit::exited && child.status == 0)
        return fail("Expected process to abort/exit non-zero, but exit code was 0.");
    if (completed)
        return fail("Death test body completed without the expected termination.");
    if (!entered)
        return fail("Death test did not reach the selected test body.");
    if (watchdog && !watchdog->attached())
        return fail("Death test did not attach its watchdog.");
    if (!contains(output, options.expected))
        return fail("Expected substring not found in output: " + options.expected);
    std::cout << "Death test passed: " << options.name << '\n';
    return 0;
}

#if defined(_WIN32)
auto arguments(int, char **) -> std::vector<std::string> { return gentest::detail::wideProcessArguments(); }
#else
auto arguments(int argc, char **argv) -> std::vector<std::string> { return {argv + 1, argv + argc}; }
#endif
} // namespace

int main(int argc, char **argv) {
    bool ordinary = false;
    try {
        auto args = arguments(argc, argv);
        if (args.size() == 1 && args.front() == "--help") {
            std::cout << deathUsage << '\n' << runUsage << '\n';
            return 0;
        }
        ordinary = !args.empty() && args.front() == "run";
        if (ordinary) {
            if (args.size() == 2 && args[1] == "--help") {
                std::cout << runUsage << '\n';
                return 0;
            }
            return runCommand(parseRun(std::span<const std::string>(args).subspan(1)));
        }
        return runDeath(parseDeath(args));
    } catch (const std::exception &e) {
        std::cerr << e.what() << '\n';
        return ordinary ? supervisorErrorExitCode : 1;
    }
}
