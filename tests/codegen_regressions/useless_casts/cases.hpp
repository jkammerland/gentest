#pragma once

#include "gentest/async.h"
#include "gentest/benchmark.h"
#include "gentest/fixture.h"
#include "gentest/test.h"

#include <string>

namespace useless_casts {

struct Node {
    int value = 1;
};

struct [[using gentest: fixture(suite)]] Shared {
    int value = 2;
};

[[using gentest: test]]
inline void plain() {}

[[using gentest: test]] [[nodiscard]] inline int returns_value() { return 1; }

[[using gentest: test, parameters(value, 1, 2)]]
inline void parameters(int value) {
    gentest::asserts::EXPECT_GT(value, 0);
}

[[using gentest: test, parameters(value, "a", "b")]]
inline void borrowed_text(const std::string &value) {
    gentest::asserts::EXPECT_EQ(value.size(), 1U);
}

[[using gentest: test]]
inline void fixtures(Node &node, Shared &shared) {
    gentest::asserts::EXPECT_NE(node.value, shared.value);
}

template <typename T> [[using gentest: test, template(T, void, int)]] [[nodiscard]] inline T returns_dependent() { return T(); }

struct Members {
    [[using gentest: test, parameters(value, 1)]]
    void member(int value) {
        gentest::asserts::EXPECT_EQ(value, 1);
    }

    template <typename T>
    [[using gentest: test, template(T, int, void)]]
    T member_dependent() {
        return T();
    }
};

[[using gentest: test, parameters(value, 1)]]
inline gentest::awaitable<void> async_case(Node &node, int value) {
    co_await gentest::async::yield();
    gentest::asserts::EXPECT_EQ(node.value, value);
}

[[using gentest: test]]
inline gentest::awaitable<int> async_value() {
    co_return 1;
}

[[using gentest: bench("void_bench")]]
inline void void_bench() {}

[[using gentest: bench("fixture_bench")]]
inline void fixture_bench(Node &node) {
    node.value += 1;
}

[[using gentest: test, death, parameters(value, 1)]]
inline void death_values(const int &value) {
    gentest::asserts::EXPECT_EQ(value, 1);
}

[[using gentest: test, death]]
inline gentest::awaitable<void> async_death(Node &node) {
    co_await gentest::async::yield();
    gentest::asserts::EXPECT_EQ(node.value, 1);
}

} // namespace useless_casts
