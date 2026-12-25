#pragma once

#include "gentest/test.h"

namespace many_cases {

// Large enough that one constant-initialized table of all cases needs more
// evaluation steps than Clang and MSVC allow.
[[using gentest: test("a_case_name_long_enough_to_need_heap_storage"), range(value, 0, 1, 3999)]]
inline void values(int value) {
    gentest::asserts::EXPECT_LT(value, 4000);
}

} // namespace many_cases
