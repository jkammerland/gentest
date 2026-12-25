#pragma once

#include "gentest/fixture.h"
#include "gentest/test.h"

namespace helper_name_constants {

using namespace gentest::asserts;

// The generated helpers name their object and fixture parameters.
inline constexpr int self = 5;
inline constexpr int fx0  = 6;

struct Node {
    int value = 77;
};

// The conversion lets a captured name compile and pass the object instead.
struct Convertible {
    operator int() const { return 42; }

    [[using gentest: test("member"), parameters(value, self)]]
    void member(int value) {
        EXPECT_EQ(value, 5);
    }

    [[using gentest: test("member_with_fixture"), parameters(value, self, fx0)]]
    void member_with_fixture(Node &node, int value) {
        EXPECT_EQ(node.value, 77);
        EXPECT_TRUE(value == 5 || value == 6);
    }
};

[[using gentest: test("free_with_fixture"), parameters(value, fx0)]]
inline void free_with_fixture(Node &node, int value) {
    EXPECT_EQ(node.value, 77);
    EXPECT_EQ(value, 6);
}

} // namespace helper_name_constants
