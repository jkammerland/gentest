#pragma once

// Both module interfaces export the same declarations from their global module fragments.
#ifdef EXPECT_THROW
#undef EXPECT_THROW
#endif
#ifdef EXPECT_NO_THROW
#undef EXPECT_NO_THROW
#endif
#ifdef ASSERT_THROW
#undef ASSERT_THROW
#endif
#ifdef ASSERT_NO_THROW
#undef ASSERT_NO_THROW
#endif

export namespace gentest {

using ::gentest::assert_eq;
using ::gentest::assert_false;
using ::gentest::assert_true;
using ::gentest::assertion;
using ::gentest::expect;
using ::gentest::expect_eq;
using ::gentest::expect_false;
using ::gentest::expect_ge;
using ::gentest::expect_gt;
using ::gentest::expect_le;
using ::gentest::expect_lt;
using ::gentest::expect_ne;
using ::gentest::expect_that;
using ::gentest::expect_true;
using ::gentest::fail;
using ::gentest::failure;
using ::gentest::format_value;
using ::gentest::require;
using ::gentest::require_eq;
using ::gentest::require_false;
using ::gentest::require_ge;
using ::gentest::require_gt;
using ::gentest::require_le;
using ::gentest::require_lt;
using ::gentest::require_ne;
using ::gentest::require_that;

namespace approx {
using ::gentest::approx::Approx;
using ::gentest::approx::operator==;
using ::gentest::approx::operator!=;
} // namespace approx

namespace match {
using ::gentest::match::AllOf;
using ::gentest::match::Any;
using ::gentest::match::AnyOf;
using ::gentest::match::ArgPredicate;
using ::gentest::match::ElementsAre;
using ::gentest::match::EndsWith;
using ::gentest::match::Eq;
using ::gentest::match::Ge;
using ::gentest::match::Gt;
using ::gentest::match::InRange;
using ::gentest::match::Le;
using ::gentest::match::Lt;
using ::gentest::match::MatchResult;
using ::gentest::match::Near;
using ::gentest::match::Not;
using ::gentest::match::StartsWith;
using ::gentest::match::StrContains;
} // namespace match

namespace asserts {
using ::gentest::asserts::ASSERT_EQ;
using ::gentest::asserts::ASSERT_FALSE;
using ::gentest::asserts::ASSERT_GE;
using ::gentest::asserts::ASSERT_GT;
using ::gentest::asserts::ASSERT_LE;
using ::gentest::asserts::ASSERT_LT;
using ::gentest::asserts::ASSERT_NE;
using ::gentest::asserts::ASSERT_NO_THROW;
using ::gentest::asserts::ASSERT_THAT;
using ::gentest::asserts::ASSERT_THROW;
using ::gentest::asserts::ASSERT_TRUE;
using ::gentest::asserts::EXPECT_EQ;
using ::gentest::asserts::EXPECT_FALSE;
using ::gentest::asserts::EXPECT_GE;
using ::gentest::asserts::EXPECT_GT;
using ::gentest::asserts::EXPECT_LE;
using ::gentest::asserts::EXPECT_LT;
using ::gentest::asserts::EXPECT_NE;
using ::gentest::asserts::EXPECT_NO_THROW;
using ::gentest::asserts::EXPECT_THAT;
using ::gentest::asserts::EXPECT_THROW;
using ::gentest::asserts::EXPECT_TRUE;
} // namespace asserts

} // namespace gentest
