// CTest checks what the runner reports when a session body ends its test.
#include "run_outcomes.hpp"

#include "gentest/runner.h"

#include <string>

namespace harness_run_outcomes {
using namespace std::chrono_literals;
using namespace gentest::harness;

namespace {
template <class Body> auto run(Body body) -> gentest::awaitable<> {
    SessionSpec spec;
    spec.topology.nodes.push_back({.name = "host"});
    const auto now = std::chrono::steady_clock::now();
    co_await runSession(std::move(spec), {.workDeadline = now + 10s, .cleanupDeadline = now + 15s}, std::move(body));
}
} // namespace

auto skip() -> gentest::awaitable<> {
    co_await run([](Session &) -> gentest::awaitable<> {
        gentest::skip("no radio");
        co_return;
    });
}

auto blocked() -> gentest::awaitable<> {
    co_await run([](Session &) -> gentest::awaitable<> {
        auto abandoned = gentest::async::promise<int>{}.get_future();
        (void)co_await abandoned;
    });
}

auto assertion() -> gentest::awaitable<> {
    co_await run([](Session &) -> gentest::awaitable<> {
        gentest::require(false, "lost the reply");
        co_return;
    });
}

auto failure() -> gentest::awaitable<> {
    co_await run([](Session &) -> gentest::awaitable<> {
        gentest::fail("lost the reply");
        co_return;
    });
}

// The error for several failures names each of them.
void combined() {
    const auto cleanup = std::make_exception_ptr(std::runtime_error("cleanup overran"));
    const auto text    = std::string(SessionRunError(false, std::make_exception_ptr(gentest::assertion("lost the reply")), cleanup).what());
    gentest::expect_eq(text, std::string("session run failed; work: failed assertion: lost the reply; cleanup: cleanup overran"));
}
} // namespace harness_run_outcomes
