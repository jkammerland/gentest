#pragma once

#include "gentest/async.h"
#include "gentest/benchmark.h"
#include "gentest/fixture.h"
#include "gentest/mock.h"
#include "gentest/test.h"

// After the gentest headers, as in a test of code that opens a window.
#include "x11_stand_in.h"

namespace x11_macros {

using namespace gentest::asserts;

struct Window {
    long handle = 7;
};

struct [[using gentest: fixture(suite)]] Display {
    long root = 3;
};

[[using gentest: test("free")]]
inline void free_case() {
    EXPECT_EQ(None, 0L);
}

[[using gentest: test("parameters"), parameters(window, None, 1L)]]
inline void parameter_case(long window) {
    EXPECT_TRUE(window == None || window == 1L);
}

[[using gentest: test("fixtures")]]
inline void fixture_case(Window &window, Display &display) {
    EXPECT_NE(window.handle, None);
    EXPECT_NE(display.root, None);
}

[[using gentest: test("async")]]
inline gentest::awaitable<void> async_case() {
    co_await gentest::async::yield();
    EXPECT_EQ(None, 0L);
}

struct Members {
    [[using gentest: test("member")]]
    void member_case() {
        EXPECT_EQ(None, 0L);
    }

    [[using gentest: bench("member_bench")]]
    void member_bench() {}
};

[[using gentest: bench("free_bench")]]
inline void free_bench() {}

[[using gentest: bench("fixture_bench")]]
inline void fixture_bench(Window &window) {
    window.handle += 1;
}

} // namespace x11_macros
