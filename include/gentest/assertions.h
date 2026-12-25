#pragma once

#include "gentest/detail/runtime_support.h"
#include "gentest/matchers.h"

#include <cmath>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gentest {

// Approximate equality helper usable with EXPECT_EQ/ASSERT_EQ via operator==.
// Example: EXPECT_EQ(3.1415, gentest::approx::Approx(3.14).abs(0.01));
//          EXPECT_EQ(gentest::approx::Approx(100).rel(2.0), 101.0);
namespace approx {

struct Approx {
    long double target;
    long double abs_epsilon{0.0L};
    long double rel_percent{0.0L}; // unit percent; 1.0 means 1%

    explicit Approx(long double v) : target(v) {}

    friend std::ostream &operator<<(std::ostream &out, const Approx &value) {
        return out << "Approx(target=" << gentest::format_value(value.target) << ", abs=" << gentest::format_value(value.abs_epsilon)
                   << ", rel=" << gentest::format_value(value.rel_percent) << "%)";
    }

    Approx &abs(long double e) {
        abs_epsilon = e < 0 ? -e : e;
        return *this;
    }

    Approx &rel(long double percent) {
        rel_percent = percent < 0 ? -percent : percent;
        return *this;
    }

    template <typename T> bool matches(const T &value) const {
        const auto a = static_cast<long double>(value);

        // Equality covers zero tolerances, signed zero and same-sign infinities.
        if (a == target)
            return true;
        if (!std::isfinite(a) || !std::isfinite(target))
            return false;

        const long double diff = std::abs(a - target);
        if (abs_epsilon > 0 && diff <= abs_epsilon)
            return true;
        if (rel_percent > 0) {
            const long double abs_a = std::abs(a);
            const long double abs_t = std::abs(target);
            const long double scale = abs_a > abs_t ? abs_a : abs_t;

            // Subtract before scaling to retain precision at the tolerance boundary.
            // Opposite-sign extremes can overflow the subtraction.
            const long double relative_diff = std::isfinite(diff) ? diff / scale : std::abs(a / scale - target / scale);
            if (relative_diff <= rel_percent / 100.0L)
                return true;
        }
        return false;
    }
};

template <typename T> inline bool operator==(const T &lhs, const Approx &rhs) { return rhs.matches(lhs); }
template <typename T> inline bool operator==(const Approx &lhs, const T &rhs) { return lhs.matches(rhs); }
template <typename T> inline bool operator!=(const T &lhs, const Approx &rhs) { return !(lhs == rhs); }
template <typename T> inline bool operator!=(const Approx &lhs, const T &rhs) { return !(lhs == rhs); }

} // namespace approx

namespace detail {

// Comparison checks take numbers and enumerators by value because a reference
// to non-const cannot bind to a bit-field. Other operands are forwarded.
template <typename T>
inline constexpr bool scalar_operand = std::is_arithmetic_v<std::remove_cvref_t<T>> || std::is_enum_v<std::remove_cvref_t<T>>;
template <typename L, typename R> inline constexpr bool scalar_operands = scalar_operand<L> && scalar_operand<R>;

} // namespace detail

template <typename T, typename Matcher>
inline void expect_that(const T &value, Matcher &&matcher, std::string_view message = {},
                        const std::source_location &location = std::source_location::current()) {
    detail::require_owner_context("assertion/expectation called");
    const auto predicate = detail::matching::to_arg_predicate<T>(std::forward<Matcher>(matcher));
    if (const auto result = detail::matching::evaluate_predicate(predicate, value); !result.matched)
        detail::record_failure(detail::format_failure_text("EXPECT_THAT", location, "{}{}actual={}; {}", message,
                                                           message.empty() ? "" : "; ", format_value(value), result.explanation),
                               location);
}

template <typename T, typename Matcher>
inline void require_that(const T &value, Matcher &&matcher, std::string_view message = {},
                         const std::source_location &location = std::source_location::current()) {
    detail::require_owner_context("assertion/expectation called");
    const auto predicate = detail::matching::to_arg_predicate<T>(std::forward<Matcher>(matcher));
    if (const auto result = detail::matching::evaluate_predicate(predicate, value); !result.matched)
        detail::fatal_assertion("ASSERT_THAT",
                                detail::format_failure_text("ASSERT_THAT", location, "{}{}actual={}; {}", message,
                                                            message.empty() ? "" : "; ", format_value(value), result.explanation),
                                location, "gentest::require_that");
}

// Record a non-fatal failure if `condition` is false; execution continues.
inline void expect(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!condition) {
        ::gentest::detail::record_failure(::gentest::detail::failure_text("EXPECT_TRUE", loc, message), loc);
    }
}

// Record a non-fatal failure if `condition` is false; execution continues.
// Alias for `expect` that keeps true/false expectation names symmetric.
inline void expect_true(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect(condition, message, loc);
}

// Record a non-fatal failure if `condition` is true; execution continues.
inline void expect_false(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (condition) {
        ::gentest::detail::record_failure(::gentest::detail::failure_text("EXPECT_FALSE", loc, message), loc);
    }
}

// Record a non-fatal failure if `lhs == rhs` does not hold; execution continues.
inline void expect_eq(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs == rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_EQ", loc, message, lhs, rhs), loc);
    }
}
inline void expect_eq(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs == rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_EQ", loc, message, lhs, rhs), loc);
    }
}

// Record a non-fatal failure if `lhs != rhs` does not hold; execution continues.
inline void expect_ne(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs != rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_NE", loc, message, lhs, rhs), loc);
    }
}
inline void expect_ne(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs != rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_NE", loc, message, lhs, rhs), loc);
    }
}

// Record a non-fatal failure if `lhs < rhs` does not hold; execution continues.
inline void expect_lt(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs < rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_LT", loc, message, lhs, rhs), loc);
    }
}
inline void expect_lt(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs < rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_LT", loc, message, lhs, rhs), loc);
    }
}

// Record a non-fatal failure if `lhs <= rhs` does not hold; execution continues.
inline void expect_le(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs <= rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_LE", loc, message, lhs, rhs), loc);
    }
}
inline void expect_le(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs <= rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_LE", loc, message, lhs, rhs), loc);
    }
}

// Record a non-fatal failure if `lhs > rhs` does not hold; execution continues.
inline void expect_gt(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs > rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_GT", loc, message, lhs, rhs), loc);
    }
}
inline void expect_gt(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs > rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_GT", loc, message, lhs, rhs), loc);
    }
}

// Record a non-fatal failure if `lhs >= rhs` does not hold; execution continues.
inline void expect_ge(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs >= rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_GE", loc, message, lhs, rhs), loc);
    }
}
inline void expect_ge(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs >= rhs)) {
        ::gentest::detail::record_failure(::gentest::detail::comparison_failure_text("EXPECT_GE", loc, message, lhs, rhs), loc);
    }
}

// Record a failure if `condition` is false and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!condition) {
        ::gentest::detail::fatal_assertion("ASSERT_TRUE", ::gentest::detail::failure_text("ASSERT_TRUE", loc, message), loc,
                                           "gentest::require");
    }
}

// Record a failure if `condition` is true and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_false(bool condition, std::string_view message = {},
                          const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (condition) {
        ::gentest::detail::fatal_assertion("ASSERT_FALSE", ::gentest::detail::failure_text("ASSERT_FALSE", loc, message), loc,
                                           "gentest::require_false");
    }
}

// Record a failure if `lhs == rhs` does not hold and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_eq(auto &&lhs, auto &&rhs, std::string_view message = {},
                       const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs == rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_EQ", ::gentest::detail::comparison_failure_text("ASSERT_EQ", loc, message, lhs, rhs),
                                           loc, "gentest::require_eq");
    }
}
inline void require_eq(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs == rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_EQ", ::gentest::detail::comparison_failure_text("ASSERT_EQ", loc, message, lhs, rhs),
                                           loc, "gentest::require_eq");
    }
}

// Record a failure if `lhs != rhs` does not hold and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_ne(auto &&lhs, auto &&rhs, std::string_view message = {},
                       const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs != rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_NE", ::gentest::detail::comparison_failure_text("ASSERT_NE", loc, message, lhs, rhs),
                                           loc, "gentest::require_ne");
    }
}
inline void require_ne(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs != rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_NE", ::gentest::detail::comparison_failure_text("ASSERT_NE", loc, message, lhs, rhs),
                                           loc, "gentest::require_ne");
    }
}

// Record a failure if `lhs < rhs` does not hold and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_lt(auto &&lhs, auto &&rhs, std::string_view message = {},
                       const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs < rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_LT", ::gentest::detail::comparison_failure_text("ASSERT_LT", loc, message, lhs, rhs),
                                           loc, "gentest::require_lt");
    }
}
inline void require_lt(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs < rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_LT", ::gentest::detail::comparison_failure_text("ASSERT_LT", loc, message, lhs, rhs),
                                           loc, "gentest::require_lt");
    }
}

// Record a failure if `lhs <= rhs` does not hold and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_le(auto &&lhs, auto &&rhs, std::string_view message = {},
                       const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs <= rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_LE", ::gentest::detail::comparison_failure_text("ASSERT_LE", loc, message, lhs, rhs),
                                           loc, "gentest::require_le");
    }
}
inline void require_le(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs <= rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_LE", ::gentest::detail::comparison_failure_text("ASSERT_LE", loc, message, lhs, rhs),
                                           loc, "gentest::require_le");
    }
}

// Record a failure if `lhs > rhs` does not hold and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_gt(auto &&lhs, auto &&rhs, std::string_view message = {},
                       const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs > rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_GT", ::gentest::detail::comparison_failure_text("ASSERT_GT", loc, message, lhs, rhs),
                                           loc, "gentest::require_gt");
    }
}
inline void require_gt(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs > rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_GT", ::gentest::detail::comparison_failure_text("ASSERT_GT", loc, message, lhs, rhs),
                                           loc, "gentest::require_gt");
    }
}

// Record a failure if `lhs >= rhs` does not hold and abort the current test.
// - Exceptions enabled: throws `gentest::assertion`
// - Exceptions disabled: terminates via `std::terminate()`
inline void require_ge(auto &&lhs, auto &&rhs, std::string_view message = {},
                       const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs >= rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_GE", ::gentest::detail::comparison_failure_text("ASSERT_GE", loc, message, lhs, rhs),
                                           loc, "gentest::require_ge");
    }
}
inline void require_ge(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    ::gentest::detail::require_owner_context("assertion/expectation called");
    if (!(lhs >= rhs)) {
        ::gentest::detail::fatal_assertion("ASSERT_GE", ::gentest::detail::comparison_failure_text("ASSERT_GE", loc, message, lhs, rhs),
                                           loc, "gentest::require_ge");
    }
}

// Optional: alias-like helpers to align with requested naming without macro pitfalls.
// Prefer `require`/`require_eq` in portable code; `assert_true`/`assert_eq` are synonyms.
inline void assert_true(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require(condition, message, loc);
}

inline void assert_false(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_false(condition, message, loc);
}

inline void assert_eq(auto &&lhs, auto &&rhs, std::string_view message = {},
                      const std::source_location &loc = std::source_location::current())
    requires(!::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    require_eq(std::forward<decltype(lhs)>(lhs), std::forward<decltype(rhs)>(rhs), message, loc);
}
inline void assert_eq(auto lhs, auto rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current())
    requires(::gentest::detail::scalar_operands<decltype(lhs), decltype(rhs)>)
{
    require_eq(lhs, rhs, message, loc);
}

// Uppercase assertion-style APIs (gtest-like) as inline functions (no macros).
// These live under gentest::asserts; test files may `using namespace gentest::asserts;`.
namespace asserts {

template <typename T, typename Matcher>
inline void EXPECT_THAT(const T &value, Matcher &&matcher, std::string_view message = {},
                        const std::source_location &location = std::source_location::current()) {
    ::gentest::expect_that(value, std::forward<Matcher>(matcher), message, location);
}

template <typename T, typename Matcher>
inline void ASSERT_THAT(const T &value, Matcher &&matcher, std::string_view message = {},
                        const std::source_location &location = std::source_location::current()) {
    ::gentest::require_that(value, std::forward<Matcher>(matcher), message, location);
}

namespace detail_internal {

template <class Expected> inline std::string_view expected_exception_name() {
#if defined(__clang__)
#if __has_feature(cxx_rtti)
    return typeid(Expected).name();
#else
    return "exception";
#endif
#elif defined(__GXX_RTTI) || defined(_CPPRTTI)
    return typeid(Expected).name();
#else
    return "exception";
#endif
}

} // namespace detail_internal

inline void EXPECT_TRUE(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_true(condition, message, loc);
}

inline void EXPECT_FALSE(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_false(condition, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_EQ(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_eq(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_EQ(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_eq(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_NE(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_ne(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_NE(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_ne(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_LT(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_lt(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_LT(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_lt(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_LE(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_le(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_LE(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_le(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_GT(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_gt(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_GT(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_gt(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_GE(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_ge(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void EXPECT_GE(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    expect_ge(lhs, rhs, message, loc);
}

inline void ASSERT_TRUE(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require(condition, message, loc);
}

inline void ASSERT_FALSE(bool condition, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_false(condition, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_EQ(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_eq(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_EQ(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_eq(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_NE(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_ne(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_NE(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_ne(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_LT(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_lt(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_LT(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_lt(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_LE(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_le(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_LE(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_le(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_GT(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_gt(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_GT(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_gt(lhs, rhs, message, loc);
}

template <class L, class R>
    requires(!::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_GE(L &&lhs, R &&rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_ge(std::forward<L>(lhs), std::forward<R>(rhs), message, loc);
}
template <class L, class R>
    requires(::gentest::detail::scalar_operands<L, R>)
inline void ASSERT_GE(L lhs, R rhs, std::string_view message = {}, const std::source_location &loc = std::source_location::current()) {
    require_ge(lhs, rhs, message, loc);
}

// Callable exception assertions. `import gentest;` consumers use these function
// templates because macros are not exported. Include-based consumers normally
// use the statement macros below, which shadow these names; parenthesize the
// name to reach the function template from include-based code:
//   (EXPECT_NO_THROW)([&] { risky(); });
//   EXPECT_THROW<std::runtime_error>([&] { risky(); }); // `<` already bypasses the macro
template <class Expected, class Fn> inline void EXPECT_THROW(Fn &&fn, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::expect_throw<Expected>(std::forward<Fn>(fn), detail_internal::expected_exception_name<Expected>(), loc);
}

template <class Fn> inline void EXPECT_NO_THROW(Fn &&fn, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::expect_no_throw(std::forward<Fn>(fn), loc);
}

template <class Expected, class Fn> inline void ASSERT_THROW(Fn &&fn, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::require_throw<Expected>(std::forward<Fn>(fn), detail_internal::expected_exception_name<Expected>(), loc);
}

template <class Fn> inline void ASSERT_NO_THROW(Fn &&fn, const std::source_location &loc = std::source_location::current()) {
    ::gentest::detail::require_no_throw(std::forward<Fn>(fn), loc);
}

} // namespace asserts

// Unconditionally throw a gentest::failure with the provided message.
inline void fail(std::string_view message) {
    ::gentest::detail::require_owner_context("fail called");
#if GENTEST_EXCEPTIONS_ENABLED
    // Unwinding or a noexcept boundary can end a supervised child before the runner catches failure.
    ::gentest::detail::record_supervised_failure(message);
    throw failure(std::string(message));
#else
    ::gentest::detail::terminate_after_assertion("gentest::fail", std::string(message));
#endif
}

} // namespace gentest

namespace gentest::detail {

// The statement macros below execute their argument as a statement. A
// lambda-expression argument is therefore only created, never called, so the
// assertion would not observe anything its body throws. No portable construct
// accepts an arbitrary statement and also yields the value of an expression
// statement, so the macros cannot call such an argument; they reject it
// instead. The check is textual: the argument starts with a lambda introducer
// (`[`, but not the `[[` of an attribute) and ends with the closing brace of
// the lambda body, optionally followed by semicolons. An invoked lambda
// (`[&] { risky(); }()`) ends with `)` and stays a valid statement.
constexpr bool statement_is_uncalled_lambda(std::string_view text) {
    constexpr std::string_view spaces     = " \t\r\n\f\v";
    constexpr std::string_view terminator = " \t\r\n\f\v;";
    const auto                 first      = text.find_first_not_of(spaces);
    const auto                 last       = text.find_last_not_of(terminator);
    if (first == std::string_view::npos || last == std::string_view::npos || last <= first)
        return false;
    if (text[first] != '[' || text[last] != '}')
        return false;
    const auto second = text.find_first_not_of(spaces, first + 1);
    return second != std::string_view::npos && text[second] != '[';
}

} // namespace gentest::detail

// gtest-like exception macros (implemented on top of gentest's source_location-based reporting).
// These are optional and can be disabled by defining GENTEST_NO_THROW_MACROS.
//
// The first argument is a statement (or several, separated by `;`) that the
// macro executes; it is not a callable. Passing a lambda-expression is a
// compile-time error because the lambda would never be called. To assert on a
// callable, call it in the statement (`EXPECT_NO_THROW(fn())`) or use the
// function templates in gentest::asserts (see above).
#ifndef GENTEST_NO_THROW_MACROS

#define GENTEST_DETAIL_REJECT_UNCALLED_LAMBDA(macro_name, statement_text)                                                                  \
    static_assert(!::gentest::detail::statement_is_uncalled_lambda(statement_text),                                                        \
                  macro_name " executes its argument as a statement, so this lambda-expression would never be called. "                    \
                             "Pass the statement itself, call the lambda in the statement, "                                               \
                             "or use the gentest::asserts function template by parenthesizing its name: (" macro_name ")(callable)")

#define EXPECT_THROW(statement, exception_type)                                                                                            \
    do {                                                                                                                                   \
        GENTEST_DETAIL_REJECT_UNCALLED_LAMBDA("EXPECT_THROW", #statement);                                                                 \
        ::gentest::detail::expect_throw<exception_type>([&] { statement; }, #exception_type, std::source_location::current());             \
    } while (false)

#define EXPECT_NO_THROW(statement)                                                                                                         \
    do {                                                                                                                                   \
        GENTEST_DETAIL_REJECT_UNCALLED_LAMBDA("EXPECT_NO_THROW", #statement);                                                              \
        ::gentest::detail::expect_no_throw([&] { statement; }, std::source_location::current());                                           \
    } while (false)

#define ASSERT_THROW(statement, exception_type)                                                                                            \
    do {                                                                                                                                   \
        GENTEST_DETAIL_REJECT_UNCALLED_LAMBDA("ASSERT_THROW", #statement);                                                                 \
        ::gentest::detail::require_throw<exception_type>([&] { statement; }, #exception_type, std::source_location::current());            \
    } while (false)

#define ASSERT_NO_THROW(statement)                                                                                                         \
    do {                                                                                                                                   \
        GENTEST_DETAIL_REJECT_UNCALLED_LAMBDA("ASSERT_NO_THROW", #statement);                                                              \
        ::gentest::detail::require_no_throw([&] { statement; }, std::source_location::current());                                          \
    } while (false)

#endif // GENTEST_NO_THROW_MACROS
