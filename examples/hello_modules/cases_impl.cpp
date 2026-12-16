module gentest_hello_modules.cases;

import gentest.assertions;

using namespace gentest::asserts;

namespace hello_modules {

void addition() {
    const auto value = 2 + 2;
    EXPECT_EQ(value, 4, "module addition result");
}

void predicate() {
    const auto predicate = [] { return true; };
    EXPECT_TRUE(predicate());
}

} // namespace hello_modules
