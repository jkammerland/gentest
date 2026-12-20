module;
#include <coroutine>

export module lifecycle;

import gentest;

export namespace lifecycle {
inline bool fail_async;
inline int  global_setups, global_teardowns, suite_setups, suite_teardowns;
inline int  local_setups, local_teardowns, calls, benches, jitters;

struct [[gentest::fixture(global)]] Global : gentest::FixtureSetup, gentest::FixtureTearDown {
    void setUp() override { ++global_setups; }
    void tearDown() override { ++global_teardowns; }
};

struct [[gentest::fixture(suite)]] Suite : gentest::FixtureSetup, gentest::FixtureTearDown {
    void setUp() override { ++suite_setups; }
    void tearDown() override { ++suite_teardowns; }
};

struct Local : gentest::AsyncFixtureSetup, gentest::AsyncFixtureTearDown {
    gentest::awaitable<void> setUp() override {
        co_await gentest::async::yield();
        ++local_setups;
    }
    gentest::awaitable<void> tearDown() override {
        co_await gentest::async::yield();
        ++local_teardowns;
    }
};

[[using gentest: test("std::check"), parameters(value, 1, 2)]]
gentest::awaitable<void> check(Suite &, Local &, int value) {
    co_await gentest::async::yield();
    gentest::expect_true(value == 1 || value == 2);
    gentest::expect_eq(suite_setups, 1);
    gentest::expect_eq(local_setups, local_teardowns + 1);
    ++calls;
    if (fail_async) {
        gentest::require_eq(value, 2);
    }
}

template <typename T>
[[using gentest: test, template(T, int), parameters(value, 3, 4)]]
T global_check(Global &, int value) {
    gentest::expect_true(value == 3 || value == 4);
    gentest::expect_eq(global_setups, 1);
    ++calls;
    return value;
}

[[gentest::bench("measure")]]
void measure() {
    ++benches;
}

[[gentest::jitter("sample")]]
void sample() {
    ++jitters;
}
} // namespace lifecycle
