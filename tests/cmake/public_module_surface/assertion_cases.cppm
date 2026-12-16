export module public_module_surface.assertion_cases;

import gentest.assertions;

// Check the narrow interface without relying on a transitive import of gentest.
export [[gentest::test]] void check_assertion_exports() {
    gentest::asserts::EXPECT_THROW<int>([] { throw 42; });
    gentest::expect_that(42, gentest::match::Eq(42));
    gentest::require_eq(3.1415, gentest::approx::Approx(3.14).abs(0.01));
}
