#include "gentest/detail/generated_runtime.h"
#include "gentest/log_sink.h"
#include "gentest/runner.h"

#include <array>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <latch>
#include <memory>
#include <semaphore>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#if !defined(_WIN32)
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace {

using namespace gentest::asserts;

volatile std::sig_atomic_t trap_count     = 0;
volatile std::sig_atomic_t in_assertion   = 0;
volatile std::sig_atomic_t misplaced_trap = 0;

void pass(void *) { gentest::log("passing body marker"); }

void fail(void *) {
    gentest::log("failing body marker");
    auto        context = gentest::get_current_context();
    std::thread worker([context] {
        auto adoption = gentest::set_current_context(context);
        gentest::log("failing worker marker");
    });
    worker.join();
    gentest::log("failing joined marker");

    in_assertion = 1;
    EXPECT_EQ(1, 2, "workflow deliberate failure");
    in_assertion = 0;
}

void skip(void *) { gentest::skip("workflow skip"); }

void xfail(void *) {
    gentest::log("expected failure marker");
    gentest::xfail("workflow expected failure");
    EXPECT_TRUE(false);
}

void xpass(void *) {
    gentest::log("unexpected pass marker");
    gentest::xfail("workflow unexpected pass");
}

gentest::awaitable<void> async_case(bool fails) {
    gentest::log(fails ? "failing async before yield" : "passing async before yield");
    co_await gentest::async::yield();
    gentest::log(fails ? "failing async after yield" : "passing async after yield");
    if (fails) {
        in_assertion = 1;
        EXPECT_TRUE(false, "workflow deliberate async failure");
        in_assertion = 0;
    }
}

auto async_pass(void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(async_case(false)); }
auto async_fail(void *) -> gentest::detail::AsyncTaskPtr { return gentest::detail::make_async_task(async_case(true)); }

void measured(void *) {
    switch (gentest::detail::bench_phase()) {
    case gentest::detail::BenchPhase::Setup: gentest::log("measured setup marker"); break;
    case gentest::detail::BenchPhase::Call: gentest::log("measured body marker"); break;
    case gentest::detail::BenchPhase::Teardown:
        gentest::log("measured teardown marker");
        EXPECT_TRUE(false, "measured teardown failure");
        break;
    case gentest::detail::BenchPhase::None: break;
    }
}

auto test_case(std::string_view name, void (*body)(void *)) -> gentest::Case {
    return {.name = name, .fn = body, .file = __FILE__, .line = __LINE__, .suite = "workflow"};
}

auto workflow_cases() -> std::vector<gentest::Case> {
    std::vector<gentest::Case> cases{
        test_case("workflow/sync/pass", &pass),
        test_case(R"case(workflow/sync/fail[param='quote', text="$() ; * ? \"])case", &fail),
        test_case("workflow/sync/skip", &skip),
        test_case("workflow/sync/xfail", &xfail),
        test_case("workflow/sync/xpass", &xpass),
        test_case("workflow/async/pass", &pass),
        test_case("workflow/async/fail[parameter=\"a b\"]", &pass),
        test_case("workflow/measured/failure", &measured),
        test_case("--seed", &pass),
        test_case("duplicates/name", &pass),
        test_case("duplicates/name", &fail),
    };
    // The failing duplicate can be selected alone, but its name remains ambiguous.
    static constexpr std::array duplicate_tags{std::string_view{"failure-only"}};
    cases.back().tags = duplicate_tags;

    cases[5].async_fn            = &async_pass;
    cases[5].is_async            = true;
    cases[6].async_fn            = &async_fail;
    cases[6].is_async            = true;
    cases[7].is_benchmark        = true;
    cases[7].benchmark.execution = gentest::BenchmarkExecution::Once;
    return cases;
}

// Each phase has enough cases to observe shuffle changes without interleaving.
auto shuffle_cases(std::vector<std::string> &names) -> std::vector<gentest::Case> {
    constexpr std::array group_names{"free", "suite_a", "suite_b", "global_a", "global_b"};
    constexpr std::array lifetimes{
        gentest::FixtureLifetime::None,         gentest::FixtureLifetime::MemberSuite,  gentest::FixtureLifetime::MemberSuite,
        gentest::FixtureLifetime::MemberGlobal, gentest::FixtureLifetime::MemberGlobal,
    };
    names.reserve(group_names.size() * 8);
    for (const auto *group : group_names) {
        for (int index = 0; index < 8; ++index) {
            names.push_back(std::string("shuffle/") + group + "/" + std::to_string(index));
        }
    }

    std::vector<gentest::Case> cases;
    for (std::size_t group = 0; group < group_names.size(); ++group) {
        for (std::size_t index = 0; index < 8; ++index) {
            auto test             = test_case(names[group * 8 + index], +[](void *) {});
            test.suite            = "shuffle";
            test.fixture_lifetime = lifetimes[group];
            if (group != 0) {
                test.fixture = group_names[group];
            }
            cases.push_back(test);
        }
    }
    return cases;
}

void register_shuffle_fixtures() {
    const auto create = +[](std::string_view, std::string &) -> std::shared_ptr<void> { return std::make_shared<int>(1); };
    for (auto name : {"suite_a", "suite_b"}) {
        gentest::detail::register_shared_fixture(gentest::detail::SharedFixtureScope::Suite, "shuffle", name, create, nullptr, nullptr);
    }
    for (auto name : {"global_a", "global_b"}) {
        gentest::detail::register_shared_fixture(gentest::detail::SharedFixtureScope::Global, "shuffle", name, create, nullptr, nullptr);
    }
}

auto restoration_probe(const char *binary) -> int {
    std::ostringstream custom_logs;
    auto               sink  = gentest::add_log_sink(gentest::make_ostream_log_sink(custom_logs));
    const auto         cases = workflow_cases();
    const char        *captured[]{binary, "--filter=workflow/async/*", "--output=failures-only", "--repeat=2", "--no-color"};
    if (gentest::run_cases(cases, captured) != 1) {
        return 81;
    }
    for (auto marker :
         {"passing async before yield", "passing async after yield", "failing async before yield", "failing async after yield"}) {
        const auto text  = custom_logs.str();
        const auto first = text.find(marker);
        if (first == std::string::npos || text.find(marker, first + 1) == std::string::npos) {
            return 82;
        }
    }
    (void)sink.remove();

    const char *ordinary[]{binary, "--run=workflow/sync/pass", "--no-color"};
    return gentest::run_cases(cases, ordinary);
}

auto debugger_probe(const char *binary) -> int {
    const auto  cases = workflow_cases();
    const char *enabled_pass[]{binary, "--run=workflow/sync/pass", "--break-on-failure", "--no-color"};
    if (gentest::run_cases(cases, enabled_pass) != 0) {
        return 83;
    }

#if defined(SIGTRAP) && !defined(_MSC_VER)
    const auto previous_handler = std::signal(
        SIGTRAP, +[](int) {
            trap_count = trap_count + 1;
            if (!in_assertion) {
                misplaced_trap = 1;
            }
        });
    const char *enabled_fail[]{binary, "--filter=workflow/*/fail*", "--kind=test", "--break-on-failure", "--repeat=2", "--no-color"};
    const auto  result = gentest::run_cases(cases, enabled_fail);
    if (result != 1 || trap_count != 4 || misplaced_trap) {
        (void)std::signal(SIGTRAP, previous_handler);
        return 84;
    }

    // A rejected nested invocation must restore its owner's debugger policy.
    auto nested = test_case(
        "nested/owner", +[](void *) {
            auto        inner = test_case("nested/inner", &pass);
            const char *inner_args[]{"gentest", "--break-on-failure", "--no-color"};
            EXPECT_EQ(gentest::run_cases(std::span{&inner, 1}, inner_args), 1);
            in_assertion = 1;
            EXPECT_TRUE(false, "nested owner failure");
            in_assertion = 0;
        });
    const char *nested_enabled[]{binary, "--break-on-failure", "--no-color"};
    const auto  nested_enabled_result = gentest::run_cases(std::span{&nested, 1}, nested_enabled);
    const char *nested_disabled[]{binary, "--no-color"};
    const auto  nested_disabled_result = gentest::run_cases(std::span{&nested, 1}, nested_disabled);
    (void)std::signal(SIGTRAP, previous_handler);
    if (nested_enabled_result != 1 || nested_disabled_result != 1 || trap_count != 5 || misplaced_trap) {
        return 86;
    }
#endif

    // A subsequent ordinary failure must not retain the earlier trap policy.
    const auto  sync_failure = cases[1];
    const char *ordinary[]{binary, "--no-color"};
    return gentest::run_cases(std::span{&sync_failure, 1}, ordinary) == 1 ? 0 : 85;
}

// Keep the worker lease until cancellation or a later case releases it.
// Each probe runs in its own process.
std::counting_semaphore<2> release_worker(0);
std::jthread               adopted_worker;

template <bool FailAtCleanup> gentest::awaitable<void> adopted_outcome() {
    std::latch adopted(1);
    adopted_worker = std::jthread([ctx = gentest::get_current_context(), &adopted] {
        auto lease = gentest::set_current_context(ctx);
        adopted.count_down();
        if (!release_worker.try_acquire_for(std::chrono::seconds(5))) {
            gentest::log("worker release timed out");
        }
    });
    adopted.wait();

    gentest::xfail("expected worker case failure");
    const auto cancel = +[](void *) noexcept {
        release_worker.release();
        if constexpr (FailAtCleanup) {
            EXPECT_TRUE(false, "expected cleanup failure");
        }
    };
    (void)gentest::detail::register_context_cancel_hook({.hook = cancel});
    co_return;
}

auto fail_fast_probe(const char *binary, bool fail_at_cleanup) -> int {
    auto first     = test_case("first", &pass);
    first.is_async = true;
    first.async_fn = fail_at_cleanup ? +[](void *) { return gentest::detail::make_async_task(adopted_outcome<true>()); }
                                     : +[](void *) { return gentest::detail::make_async_task(adopted_outcome<false>()); };
    auto second    = test_case("second", +[](void *) { release_worker.release(); });

    const std::array cases{first, second};
    const char      *args[]{binary, "--fail-fast", "--no-color"};
    return gentest::run_cases(cases, args);
}

enum class FixtureFailure { None, Setup, Teardown };

template <FixtureFailure Failure> struct LoggingFixture final : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> setUp() override {
        gentest::log("setup before yield");
        co_await gentest::async::yield();
        gentest::log("setup after yield");
        EXPECT_TRUE(Failure != FixtureFailure::Setup, "deliberate setup failure");
    }

    gentest::awaitable<void> tearDown() override {
        gentest::log("teardown before yield");
        co_await gentest::async::yield();
        gentest::log("teardown after yield");
        EXPECT_TRUE(Failure != FixtureFailure::Teardown, "deliberate teardown failure");
    }
};

template <FixtureFailure Failure> auto fixture_probe(const char *binary, const char *output) -> int {
    gentest::detail::register_shared_fixture<LoggingFixture<Failure>>(gentest::detail::SharedFixtureScope::Suite, "hooks", "logging");
    auto test             = test_case("hooks/body", &pass);
    test.suite            = "hooks";
    test.fixture          = "logging";
    test.fixture_lifetime = gentest::FixtureLifetime::MemberSuite;
    const char *args[]{binary, output, "--no-color"};
    return gentest::run_cases(std::span{&test, 1}, args);
}

auto blocked_probe(const char *binary) -> int {
    const auto create = +[](std::string_view, std::string &reason) -> std::shared_ptr<void> {
        gentest::log("fixture allocation marker");
        reason = "deliberate unavailable fixture";
        return {};
    };
    gentest::detail::register_shared_fixture(gentest::detail::SharedFixtureScope::Suite, "blocked", "unavailable", create, nullptr,
                                             nullptr);
    auto test             = test_case("blocked/case", &pass);
    test.suite            = "blocked";
    test.fixture          = "unavailable";
    test.fixture_lifetime = gentest::FixtureLifetime::MemberSuite;
    const char *args[]{binary, "--output=failures-only", "--no-color"};
    return gentest::run_cases(std::span{&test, 1}, args);
}

// _Exit skips every flush, as a crash or a killed hanging process does.
auto crash_probe(const char *binary, const char *order) -> int {
    const auto crash = +[](void *) {
        gentest::log("last message before the crash");
        std::_Exit(7);
    };
    auto skipped        = test_case("crash/b_skipped", &pass);
    skipped.should_skip = true;

    const std::array cases{test_case("crash/a_pass", &pass), skipped, test_case("crash/c_crash", crash)};
    const char      *args[]{binary, order, "--no-color"};
    return gentest::run_cases(cases, args);
}

auto measured_crash_probe(const char *binary) -> int {
    const auto log_call = +[](void *) {
        if (gentest::detail::bench_phase() == gentest::detail::BenchPhase::Call) {
            gentest::log("timed call marker");
        }
    };
    auto first                = test_case("crash/a_logs", log_call);
    first.is_benchmark        = true;
    first.benchmark.execution = gentest::BenchmarkExecution::Once;
    auto second               = first;
    second.name               = "crash/b_crash";
    second.fn                 = +[](void *) { std::_Exit(7); };

    const std::array cases{first, second};
    const char      *args[]{binary, "--no-color"};
    return gentest::run_cases(cases, args);
}

void exit_successfully(void *) {
    if (std::fputs("buffered output", stdout) != EOF) {
        std::exit(0);
    }
}

void fail_connection() {
    gentest::expect(false, "cannot reach the server");
    throw std::runtime_error("null handle");
}

void fail_cleanup() {
    gentest::expect(false, "first cleanup failure");
    gentest::expect(false, "second cleanup failure");
}

struct FailingSetup : gentest::FixtureSetup {
    void setUp() override { fail_connection(); }
};

struct FailingAsyncSetup : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        fail_connection();
    }
};

struct FailingCreation {
    FailingCreation() { fail_connection(); }
};

struct FailingTeardown : gentest::FixtureTearDown {
    void tearDown() override { fail_cleanup(); }
};

struct FailingAsyncTeardown : gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        fail_cleanup();
    }
};

template <typename Fixture> auto shared_fixture_case(std::string_view name) -> gentest::Case {
    gentest::detail::register_shared_fixture<Fixture>(gentest::detail::SharedFixtureScope::Global, "", name);
    auto test             = test_case(name, &pass);
    test.fixture          = name;
    test.fixture_lifetime = gentest::FixtureLifetime::MemberGlobal;
    return test;
}

// A shared fixture phase can fail for several reasons at once.
auto shared_failures_probe(std::vector<const char *> args) -> int {
    args.erase(args.begin() + 1);
    const std::array cases{
        shared_fixture_case<FailingSetup>("shared/setup"),
        shared_fixture_case<FailingAsyncSetup>("shared/async_setup"),
        shared_fixture_case<FailingCreation>("shared/creation"),
        shared_fixture_case<FailingTeardown>("shared/teardown"),
        shared_fixture_case<FailingAsyncTeardown>("shared/async_teardown"),
    };
    return gentest::run_cases(cases, args);
}

void fail_and_exit() {
    gentest::expect(false, "failure recorded before the exit");
    exit_successfully(nullptr);
}

struct ExitingSetup : gentest::FixtureSetup {
    void setUp() override { fail_and_exit(); }
};

struct ExitingAsyncSetup : gentest::AsyncFixtureSetup {
    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        fail_and_exit();
    }
};

struct ExitingAsyncTeardown : gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        fail_and_exit();
    }
};

// Exits in the middle of a log write, while the runner holds its console lock. A signal handler can do the same.
class ExitingBuffer final : public std::stringbuf {
    auto sync() -> int override {
        if (!std::exchange(exited_, true)) {
            fail_and_exit();
        }
        return 0;
    }

    bool exited_ = false;
};

void exit_during_log_write(void *) {
    ExitingBuffer buffer;
    auto         *previous = std::cout.rdbuf(&buffer);
    gentest::log("interrupted message");
    (void)std::cout.rdbuf(previous);
}

// The runner must not destroy the sinks of an unfinished run, because other threads can still log.
struct NoisySink final : gentest::LogSink {
    ~NoisySink() override { (void)std::fputs("log sink destroyed\n", stderr); }
    void write(std::string_view) noexcept override {}
};

void exit_with_log_sink(void *) {
    (void)gentest::add_log_sink(std::make_shared<NoisySink>());
    fail_and_exit();
}

// Destroyed at exit, like the logger of an application.
struct ApplicationLog {
    ~ApplicationLog() { alive = false; }
    static void        use() { static const ApplicationLog log; }
    static inline bool alive = true;
};

struct ForwardingSink final : gentest::LogSink {
    ~ForwardingSink() override {
        (void)std::fputs(ApplicationLog::alive ? "log sink released first\n" : "log sink released too late\n", stderr);
    }
    void write(std::string_view) noexcept override {}
};

void add_forwarding_sink(void *) {
    ApplicationLog::use();
    (void)gentest::add_log_sink(std::make_shared<ForwardingSink>());
}

// The exit handler of a run must report an exit by code under test, and only that.
auto exit_probe(const char *binary, std::string_view scenario) -> int {
    const char *args[]{binary, "--no-color"};
    std::vector cases{test_case("exit/a_fails", &fail), test_case("exit/b_exits", &exit_successfully), test_case("exit/c_later", &pass)};
    if (scenario == "after-run") {
        const auto result = gentest::run_cases(std::span{&cases.back(), 1}, args);
        std::exit(result == 0 ? 5 : 6);
    }
    if (scenario == "sink-release") {
        cases[1].fn = &add_forwarding_sink;
        return gentest::run_cases(std::span{&cases[1], 1}, args);
    }
    if (scenario == "worker") {
        cases[1].fn = +[](void *) { std::thread([] { exit_successfully(nullptr); }).join(); };
    }
    if (scenario == "async") {
        cases[1].is_async = true;
        cases[1].async_fn = +[](void *) {
            return gentest::detail::make_async_task([]() -> gentest::awaitable<void> {
                co_await gentest::async::yield();
                exit_successfully(nullptr);
            }());
        };
    }
    if (scenario == "bench") {
        cases[1].is_benchmark = true;
    }
    if (scenario == "failed") {
        cases[1].fn = +[](void *) { fail_and_exit(); };
    }
    if (scenario == "log-sink") {
        cases[1].fn = &exit_with_log_sink;
    }
    if (scenario == "log-write") {
        cases[1].fn = &exit_during_log_write;
    }
    if (scenario == "setup") {
        cases[1] = shared_fixture_case<ExitingSetup>("exit/b_exits");
    }
    if (scenario == "async-setup") {
        cases[1] = shared_fixture_case<ExitingAsyncSetup>("exit/b_exits");
    }
    if (scenario == "async-teardown") {
        cases[1] = shared_fixture_case<ExitingAsyncTeardown>("exit/b_exits");
    }
#if !defined(_WIN32)
    if (scenario == "forked-child") {
        // A child inherits the handler, but neither its exit nor a run of its own is this run's.
        cases[1].fn = +[](void *) {
            for (const bool runs_cases : {false, true}) {
                const auto child = ::fork();
                if (child == 0) {
                    const auto  inner = test_case("exit/child", &pass);
                    const char *inner_args[]{"child", "--no-color"};
                    if (runs_cases) {
                        (void)gentest::run_cases(std::span{&inner, 1}, inner_args);
                    }
                    std::exit(9);
                }
                int status = 0;
                EXPECT_EQ(::waitpid(child, &status, 0), child);
                EXPECT_TRUE(WIFEXITED(status));
                EXPECT_EQ(WEXITSTATUS(status), 9);
            }
        };
    }
#endif
    return gentest::run_cases(cases, args);
}

// Leaves the run in another directory, which no longer exists where the platform allows that.
auto directory_probe(std::vector<const char *> args) -> int {
    args.erase(args.begin() + 1);
    const auto leave = +[](void *) {
        gentest::record_property("left", true);
        std::filesystem::create_directory("elsewhere");
        std::filesystem::current_path("elsewhere");
#if !defined(_WIN32)
        std::filesystem::remove(std::filesystem::current_path());
#endif
    };
    const auto test = test_case("directory/leaves", leave);
    return gentest::run_cases(std::span{&test, 1}, args);
}

// Every message is recorded twice, so the summary must also remove repeats.
void many_failures(void *) {
    for (int repeat = 0; repeat < 2; ++repeat) {
        for (int index = 0; index < 60'000; ++index) {
            gentest::detail::record_failure("distinct failure " + std::to_string(index));
        }
    }
}

auto many_failures_probe(std::vector<const char *> args) -> int {
    args.erase(args.begin() + 1);
    std::array cases{test_case("many/failures", &many_failures),
                     test_case(
                         "many/measured", +[](void *) {
                             if (gentest::detail::bench_phase() == gentest::detail::BenchPhase::Teardown) {
                                 many_failures(nullptr);
                             }
                         })};
    cases[1].is_benchmark = true;
    return gentest::run_cases(cases, args);
}

} // namespace

int main(int argc, char **argv) {
    if (argc == 2 && std::string_view(argv[1]) == "--probe=restoration") {
        return restoration_probe(argv[0]);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--probe=debugger") {
        return debugger_probe(argv[0]);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--probe=xpass") {
        return fail_fast_probe(argv[0], false);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--probe=cleanup-xfail") {
        return fail_fast_probe(argv[0], true);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--probe=fixture-pass") {
        return fixture_probe<FixtureFailure::None>(argv[0], argv[2]);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--probe=fixture-setup") {
        return fixture_probe<FixtureFailure::Setup>(argv[0], argv[2]);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--probe=fixture-teardown") {
        return fixture_probe<FixtureFailure::Teardown>(argv[0], argv[2]);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--probe=blocked") {
        return blocked_probe(argv[0]);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--probe=crash") {
        return crash_probe(argv[0], argv[2]);
    }
    if (argc == 2 && std::string_view(argv[1]) == "--probe=measured-crash") {
        return measured_crash_probe(argv[0]);
    }
    if (argc == 3 && std::string_view(argv[1]) == "--probe=exit") {
        return exit_probe(argv[0], argv[2]);
    }
    if (argc > 1 && std::string_view(argv[1]) == "--probe=shared-failures") {
        return shared_failures_probe({argv, argv + argc});
    }
    if (argc > 1 && std::string_view(argv[1]) == "--probe=directory") {
        return directory_probe({argv, argv + argc});
    }
    if (argc > 1 && std::string_view(argv[1]) == "--probe=many-failures") {
        return many_failures_probe({argv, argv + argc});
    }

    std::vector<const char *> args(argv, argv + argc);
    std::vector<std::string>  shuffle_names;
    auto                      cases    = workflow_cases();
    auto                      shuffled = shuffle_cases(shuffle_names);
    cases.insert(cases.end(), shuffled.begin(), shuffled.end());
    register_shuffle_fixtures();
    return gentest::run_cases(cases, args);
}
