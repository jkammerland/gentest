#pragma once

// Integration adapter for libassert -> gentest.
//
// Usage in a test TU (your cases.cpp):
//   #include "gentest/assert_libassert.h"  // installs handler
//   [[using gentest: test("suite/name")]]
//   void t() { ASSERT(1 + 1 == 2); /* or other libassert macros */ }
//
// This header installs a libassert failure handler that reports failures into
// gentest's current test context. EXPECT-style checks are recorded as non-fatal
// failures; ASSERT/PANIC/UNREACHABLE-style checks abort the current test by
// throwing gentest::assertion so the runner can continue with the next test.

#include <cstdio>
#include <exception>
#include <gentest/runner.h>
#include <libassert/assert.hpp>
#include <string>
#include <string_view>
#include <utility>

namespace gentest::libassert_integration {

// Defer to gentest's global exceptions detection
#ifndef GENTEST_EXCEPTIONS_ENABLED
#if defined(__cpp_exceptions) || defined(__EXCEPTIONS) || defined(_CPPUNWIND)
#define GENTEST_EXCEPTIONS_ENABLED 1
#else
#define GENTEST_EXCEPTIONS_ENABLED 0
#endif
#endif

inline void failure_handler(const ::libassert::assertion_info &info) {
    // Reports keep the message, so take libassert's text without terminal colors.
    std::string message = info.to_string(0, ::libassert::color_scheme::blank);

    const std::string_view macro = info.macro_name;
    if (macro == "EXPECT" || macro == "EXPECT_EQ" || macro == "EXPECT_NE") {
        ::gentest::detail::record_failure(std::move(message));
        return;
    }

#if GENTEST_EXCEPTIONS_ENABLED
    ::gentest::detail::record_failure(std::move(message));
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
    throw ::gentest::detail::recorded_assertion(std::string("libassert::") + std::string(macro));
#else
    ::gentest::detail::terminate_after_assertion("libassert", std::move(message));
#endif
}

// Install the handler globally. Call once early in program init, or rely on
// the static initializer below by including this header in your test TU.
inline void install() { ::libassert::set_failure_handler(&failure_handler); }

// Static initializer to auto-install when the header is included in a TU.
struct AutoInstall {
    AutoInstall() { install(); }
};
// NOLINTNEXTLINE(bugprone-throwing-static-initialization,cert-err58-cpp)
inline static AutoInstall _auto_install{};

} // namespace gentest::libassert_integration

// Give libassert the name of the failing check. A nested ASSERT can share
// the same source location as an EXPECT and must still stop the case.
// Leave the fourth argument empty so only the failure handler runs.
#ifndef GENTEST_NO_EXPECT_MACROS

#define EXPECT(expr, ...) LIBASSERT_INVOKE((expr), "EXPECT", assertion, , __VA_ARGS__)

#define EXPECT_EQ(lhs, rhs, ...) LIBASSERT_INVOKE(((lhs) == (rhs)), "EXPECT_EQ", assertion, , __VA_ARGS__)

#define EXPECT_NE(lhs, rhs, ...) LIBASSERT_INVOKE(((lhs) != (rhs)), "EXPECT_NE", assertion, , __VA_ARGS__)

#endif // GENTEST_NO_EXPECT_MACROS

#ifndef GENTEST_NO_ASSERT_EQ_MACROS

#define ASSERT_EQ(lhs, rhs, ...) ASSERT(((lhs) == (rhs)), ##__VA_ARGS__)
#define ASSERT_NE(lhs, rhs, ...) ASSERT(((lhs) != (rhs)), ##__VA_ARGS__)

#endif // GENTEST_NO_ASSERT_EQ_MACROS
