#pragma once

// Everything this header uses comes from the target's precompiled header.
#if !defined(GENTEST_REGRESSION_FROM_PCH)
#error "the precompiled header is not in effect"
#endif

namespace precompiled_header {

[[using gentest: test("sizes"), parameters(text, "a", "b")]]
inline void sizes(const std::string &text) {
    const std::vector<std::string> values(2, text);
    gentest::asserts::EXPECT_EQ(values.size(), 2U);
}

} // namespace precompiled_header
