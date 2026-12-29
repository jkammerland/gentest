export module gentest_hello_modules.cases;

import gentest;

using namespace gentest::asserts;

export namespace hello_modules {

[[gentest::test]]
void addition() {
    EXPECT_EQ(2 + 2, 4);
}

[[gentest::test]]
void predicate() {
    const auto is_even = [](int n) { return n % 2 == 0; };
    EXPECT_TRUE(is_even(4));
}

} // namespace hello_modules
