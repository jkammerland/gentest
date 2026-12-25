#pragma once

#include "cases.hpp"

namespace precompiled_header {

[[using gentest: test("reused")]]
inline void reused() {
    gentest::asserts::EXPECT_TRUE(std::vector<int>{}.empty());
}

} // namespace precompiled_header
