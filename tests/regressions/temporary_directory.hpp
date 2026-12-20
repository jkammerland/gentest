#pragma once

#include "gentest/runner.h"
#include "gentest/temporary_directory.h"

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <latch>
#include <stdexcept>
#include <stop_token>
#include <thread>

namespace temporary_directory {

namespace fs = std::filesystem;

inline void writeProbe(const gentest::TemporaryDirectory &directory) {
    gentest::assert_true(fs::is_directory(directory.path()));
#ifndef _WIN32
    constexpr auto other_permissions = fs::perms::group_all | fs::perms::others_all;
    gentest::assert_true((fs::status(directory.path()).permissions() & other_permissions) == fs::perms::none);
#endif

    std::ofstream probe(directory.path() / "probe.txt");
    probe << "fixture probe\n";
    probe.close();
    gentest::assert_true(probe.good());
}

[[gentest::test("pass")]] inline void passing(gentest::TemporaryDirectory &directory) {
    directory.keepOnFailure();
    writeProbe(directory);
}

[[gentest::test("skip")]] inline void skipping(gentest::TemporaryDirectory &directory) {
    directory.keepOnFailure();
    writeProbe(directory);
    gentest::skip("fixture skip");
}

[[gentest::test]] inline void cleanFailure(gentest::TemporaryDirectory &directory) {
    writeProbe(directory);
    throw std::runtime_error("fixture exception with cleanup");
}

[[using gentest: test, tag("deferred")]] inline void keepException(gentest::TemporaryDirectory &directory) {
    writeProbe(directory);
    directory.keepOnFailure();
    throw std::runtime_error("fixture exception with retention");
}

[[gentest::test]] inline auto keepAssertion(gentest::TemporaryDirectory &directory) -> gentest::awaitable<> {
    writeProbe(directory);
    directory.keepOnFailure();
    co_await gentest::async::yield();
    gentest::assert_true(false, "fatal fixture assertion");
}

[[gentest::test]] inline auto keepCanceled(gentest::TemporaryDirectory &directory) -> gentest::awaitable<> {
    writeProbe(directory);
    directory.keepOnFailure();
    gentest::expect(false, "failure before suspension");

    gentest::async::manual_event never;
    co_await never.wait("never");
}

[[using gentest: test, tag("deferred")]] inline auto deferredCanceled(gentest::TemporaryDirectory &directory) -> gentest::awaitable<> {
    writeProbe(directory);
    directory.keepOnFailure();
    gentest::expect(false, "failure before deferred cancellation");

    // A standalone run has no sibling to request stop and release the worker.
    if (!std::getenv("GENTEST_TEST_DEFERRED_PAIR"))
        co_return;

    // Keep an adopted lease until fail-fast requests stop, forcing deferred cleanup.
    std::latch   ready(1);
    std::jthread worker([context = gentest::get_current_context(), &ready] {
        auto               lease = gentest::set_current_context(context);
        std::latch         stopped(1);
        std::stop_callback onStop(context.stop_token(), [&] { stopped.count_down(); });
        ready.count_down();
        stopped.wait();
    });
    ready.wait();
    gentest::log("deferred worker adopted context");

    gentest::async::manual_event never;
    co_await never.wait("never");
}

[[using gentest: test, tag("deferred")]] inline auto cleanCanceled(gentest::TemporaryDirectory &directory) -> gentest::awaitable<> {
    writeProbe(directory);
    directory.keepOnFailure();
    gentest::log("suspending without a failure");

    gentest::async::manual_event never;
    co_await never.wait("never");
}

struct FailingSetup : gentest::FixtureSetup {
    void setUp() override { throw std::runtime_error("setup after directory creation failed"); }
};

[[gentest::test]] inline void cleanupAfterSetupFailure(gentest::TemporaryDirectory &, FailingSetup &) {
    gentest::fail("case body should never run");
}

struct FailingTeardown : gentest::FixtureTearDown {
    void tearDown() override { throw std::runtime_error("teardown after directory release failed"); }
};

[[gentest::test]] inline void keepTeardown(FailingTeardown &, gentest::TemporaryDirectory &directory) {
    writeProbe(directory);
    directory.keepOnFailure();
}

[[using gentest: bench("keepMeasurement"), bench_once]] inline void keepMeasurement(gentest::TemporaryDirectory &directory) {
    directory.keepOnFailure();
    gentest::expect(false, "measured call failed");
}

} // namespace temporary_directory
