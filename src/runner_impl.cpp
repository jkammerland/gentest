#include "death_watchdog.h"
#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/registry_runtime.h"
#include "gentest/detail/runtime_context.h"
#include "gentest/runner.h"
#include "output_capture_internal.h"
#include "runner_cli.h"
#include "runner_context_scope.h"
#include "runner_entry.h"
#include "runner_orchestrator.h"
#include "runner_paths.h"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <fmt/format.h>
#include <fstream>
#include <iterator>
#include <mutex>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#if !defined(_WIN32)
#include <unistd.h>
#endif

namespace {
thread_local const std::filesystem::path *death_test_marker = nullptr;

struct DeathTestProtocolScope {
    const std::filesystem::path *previous = death_test_marker;
    explicit DeathTestProtocolScope(const std::filesystem::path *path) { death_test_marker = path; }
    bool recordResult(std::string_view name, std::string_view status) const {
        std::ofstream result(*death_test_marker, std::ios::binary | std::ios::trunc);
        result << name << '\n' << status;
        result.close();
        death_test_marker = nullptr;
        return static_cast<bool>(result);
    }
    ~DeathTestProtocolScope() {
        gentest::detail::notify_case_body_finish();
        death_test_marker = previous;
    }
};

#if defined(_WIN32)
auto process_id() -> long { return 1; } // Without fork, one process owns every run it knows about.
#else
auto process_id() -> long { return static_cast<long>(::getpid()); }
#endif

std::atomic<long> guarded_process{0};
std::atomic<int>  guarded_runs{0};

void fail_early_exit() {
    if (!gentest::detail::runInProgress())
        return;

    // Never wait for the lock of the context. A worker releases it at once, but the exit can also come from a signal
    // handler that interrupted this thread while it held the lock.
    auto                        *context = const_cast<gentest::detail::TestContextInfo *>(gentest::runner::detail::entered_context);
    std::unique_lock<std::mutex> lock;
    std::span<const std::string> failures;
    if (context) {
        lock = std::unique_lock(context->mtx, std::defer_lock);
        for (int attempt = 0; attempt < 1000 && !lock.try_lock(); ++attempt)
            std::this_thread::yield();
        if (lock)
            failures = context->failures;
    }

    // Such a handler can also have interrupted the allocator, so a message of the usual size does not allocate.
    fmt::memory_buffer message;
    fmt::format_to(std::back_inserter(message),
                   "gentest: fatal: the process called std::exit() {}{}.\n"
                   "        Later cases did not run, and no summary or report was written.{}",
                   context ? "in " : "during the test run", context ? std::string_view(context->display_name) : std::string_view{},
                   failures.empty() ? "" : "\n        Recorded failures:");
    gentest::detail::failProcessExit({message.data(), message.size()}, failures);
}

// A case, or code it calls, can end the process with std::exit(0). That status would hide
// recorded failures and the cases that never ran.
class EarlyExitGuard {
  public:
    explicit EarlyExitGuard(bool armed) : armed_(armed) {
        if (!armed_)
            return;

        // The handler uses the output state, which must therefore be created first.
        static const bool registered = [] {
            gentest::detail::prepareFrameworkOutput();
            return std::atexit(&fail_early_exit) == 0;
        }();
        (void)registered;

        // A forked child that starts its own run does not own the runs it inherited.
        if (guarded_process.exchange(process_id()) != process_id())
            guarded_runs.store(0);
        ++guarded_runs;
    }
    EarlyExitGuard(const EarlyExitGuard &)            = delete;
    EarlyExitGuard &operator=(const EarlyExitGuard &) = delete;
    ~EarlyExitGuard() {
        if (armed_)
            --guarded_runs;
    }

  private:
    bool armed_;
};

struct CaseRegistry {
    std::vector<gentest::Case> cases;
    bool                       sorted = false;
    std::mutex                 mtx;
};

auto case_registry() -> CaseRegistry & {
    static CaseRegistry reg;
    return reg;
}

void sort_cases(std::vector<gentest::Case> &cases) {
    std::ranges::sort(cases, [](const gentest::Case &lhs, const gentest::Case &rhs) {
        if (lhs.name != rhs.name)
            return lhs.name < rhs.name;
        if (lhs.file != rhs.file)
            return lhs.file < rhs.file;
        return lhs.line < rhs.line;
    });
}

auto sorted_case_copy(std::span<const gentest::Case> cases) -> std::vector<gentest::Case> {
    std::vector<gentest::Case> sorted(cases.begin(), cases.end());
    sort_cases(sorted);
    return sorted;
}

auto snapshot_cases() -> std::vector<gentest::Case> {
    auto                       &reg = case_registry();
    std::lock_guard<std::mutex> lk(reg.mtx);
    if (!reg.sorted) {
        sort_cases(reg.cases);
        reg.sorted = true;
    }
    return reg.cases;
}

auto run_sorted_cases(std::span<const gentest::Case> cases, const gentest::runner::CliOptions &parsed,
                      const gentest::RunConfiguration &configuration) -> int {
    std::filesystem::path marker;

#if defined(_WIN32)
    // A supervised test can supply a main() that uses narrow arguments.
    auto        options = parsed;
    std::string exact_name;
    if (options.death_wide) {
        for (const auto &arg : gentest::detail::wideProcessArguments()) {
            const std::string_view value = arg;
            if (value.starts_with("--run="))
                exact_name = value.substr(6);
            constexpr std::string_view prefix = "--gentest-death-marker=";
            if (value.starts_with(prefix)) {
                const auto bytes = value.substr(prefix.size());
                marker           = std::u8string(bytes.begin(), bytes.end());
            }
        }
        if (exact_name.empty() || marker.empty())
            return 1;
        options.run_name = exact_name.c_str();
    }
#else
    const auto &options = parsed;
#endif
    if (marker.empty() && options.death_test_marker)
        marker = gentest::runner::argumentPath(options.death_test_marker, options.utf8_paths);
    auto watched = configuration;
    if (options.death_watchdog) {
        try {
            auto path        = marker;
            watched.notifier = gentest::detail::deathWatchdogNotifier(path += ".watchdog", configuration.notifier);
        } catch (const std::exception &e) {
            (void)std::fprintf(stderr, "Cannot attach death-test watchdog: %s\n", e.what());
            return 1;
        }
    }
    gentest::detail::FrameworkRunScope events(watched);
    DeathTestProtocolScope             protocol(options.death_test_marker ? &marker : nullptr);
    // The supervisor of a death test needs the status that the case chose.
    const EarlyExitGuard early_exit(options.mode == gentest::runner::Mode::Execute && !options.death_test_marker);
    const int            result = gentest::runner::run_from_options(cases, options);
    events.finish();
    if (events.failed())
        return 1;
    // Only the runner can confirm a missing or skipped case. User code can
    // print the same diagnostic or exit with the same status.
    if (options.death_test_marker && result == gentest::runner::kExitCaseNotFound && !protocol.recordResult(options.run_name, "missing"))
        return 1;
    if (options.death_test_marker && options.skip_return_code != 0 && result == options.skip_return_code &&
        !protocol.recordResult(options.run_name, "skipped"))
        return 1;
    return result;
}

auto run_registered_cases(std::span<const char *> args, const gentest::RunConfiguration &configuration, bool utf8_paths = false) -> int {
    gentest::runner::CliOptions opt{};
    if (!gentest::runner::parse_cli(args, opt))
        return 1;

    opt.utf8_paths   = utf8_paths;
    const auto cases = snapshot_cases();
    return run_sorted_cases(cases, opt, configuration);
}
} // namespace

namespace gentest::detail {

// A forked child inherits the exit handlers, but its exit does not end the run.
auto runInProgress() noexcept -> bool { return guarded_runs.load() > 0 && guarded_process.load() == process_id(); }

void record_supervised_failure(std::string_view message) {
    if (!death_test_marker)
        return;

    // The body can exit before the runner flushes its buffered failures.
    auto          path = *death_test_marker;
    std::ofstream failure(path += ".failure", std::ios::binary | std::ios::app);
    failure << message << '\n';
    failure.close();
    if (!failure) {
        (void)std::fputs("Cannot record supervised assertion failure\n", stderr);
        // A normal exit always fails an armed death test, even if its files are unwritable.
        std::_Exit(0);
    }
}

void notify_case_body_start() {
    if (!death_test_marker)
        return;

    const auto    context = current_test();
    std::ofstream marker(*death_test_marker, std::ios::binary | std::ios::trunc);
    if (context)
        marker << context->display_name;
    marker.close();
    if (!context || !marker)
        throw gentest::failure("cannot write death-test body-entry marker");
}

void notify_case_body_finish() noexcept {
    if (!death_test_marker)
        return;
    std::ofstream marker(*death_test_marker, std::ios::binary | std::ios::app);
    marker << "\ncompleted";
}

void register_cases(std::span<const Case> cases) {
    auto                       &reg = case_registry();
    std::lock_guard<std::mutex> lk(reg.mtx);
    reg.cases.insert(reg.cases.end(), cases.begin(), cases.end());
    reg.sorted = false;
}

auto snapshot_registered_cases() -> std::vector<Case> { return snapshot_cases(); }

#if defined(_WIN32)
auto runWindowsMain() -> int {
    // The narrow Windows argv can replace characters in case selectors and paths.
    std::vector<std::string> arguments;
    try {
        arguments = wideProcessArguments(0);
    } catch (const std::exception &error) {
        (void)std::fprintf(stderr, "Cannot read arguments: %s\n", error.what());
        return 1;
    }

    std::vector<const char *> argv;
    argv.reserve(arguments.size());
    for (const auto &argument : arguments)
        argv.push_back(argument.c_str());
    return run_registered_cases(argv, {}, /*utf8_paths=*/true);
}
#endif
} // namespace gentest::detail

namespace gentest {
auto registered_cases() -> std::vector<Case> { return snapshot_cases(); }

auto run_cases(std::span<const Case> cases, std::span<const char *> args) -> int { return run_cases(cases, args, {}); }

auto run_cases(std::span<const Case> cases, std::span<const char *> args, const RunConfiguration &configuration) -> int {
    gentest::runner::CliOptions opt{};
    if (!gentest::runner::parse_cli(args, opt))
        return 1;

    const auto sorted_cases = sorted_case_copy(cases);
    return run_sorted_cases(sorted_cases, opt, configuration);
}

auto run_all_tests(std::span<const char *> args) -> int { return run_all_tests(args, {}); }

auto run_all_tests(std::span<const char *> args, const RunConfiguration &configuration) -> int {
    return run_registered_cases(args, configuration);
}

auto run_all_tests(int argc, char **argv) -> int { return run_all_tests(argc, argv, {}); }

auto run_all_tests(int argc, char **argv, const RunConfiguration &configuration) -> int {
    std::vector<const char *> a;
    a.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i)
        a.push_back(argv[i]);
    return run_all_tests(std::span<const char *>{a.data(), a.size()}, configuration);
}

} // namespace gentest
