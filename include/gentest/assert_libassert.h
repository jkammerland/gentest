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
#include <source_location>
#include <string>
#include <string_view>
#include <utility>

namespace gentest::libassert_integration {

// The EXPECT running on the current thread, to emulate EXPECT semantics while
// still leveraging libassert's ASSERT decomposition. An ASSERT in a function
// called by its operands runs in the same scope but has another location, and
// stays fatal.
inline thread_local const std::source_location *g_expect_location = nullptr;

struct NonFatalGuard {
    explicit NonFatalGuard(const std::source_location &location) : outer(std::exchange(g_expect_location, &location)) {}
    ~NonFatalGuard() { g_expect_location = outer; }
    NonFatalGuard(const NonFatalGuard &)            = delete;
    NonFatalGuard &operator=(const NonFatalGuard &) = delete;

    const std::source_location *outer;
};

inline bool is_nonfatal_failure(const ::libassert::assertion_info &info) {
    return g_expect_location != nullptr && info.line == g_expect_location->line() && info.file_name == g_expect_location->file_name();
}

template <class F> inline decltype(auto) with_nonfatal(F &&fn, const std::source_location &location = std::source_location::current()) {
    NonFatalGuard g(location);
    return fn();
}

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

    // Heuristic: treat macros containing "EXPECT" as non-fatal (if present in the
    // toolchain); everything else fatal. This mirrors gtest/catch behavior for
    // EXPECT vs ASSERT without coupling to libassert internals.
    const std::string_view macro           = info.macro_name;
    const bool             is_expect_macro = macro.find("EXPECT") != std::string_view::npos;
    const bool             is_expect_scope = is_nonfatal_failure(info);

    if (is_expect_macro || is_expect_scope) {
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

// Convenience macros providing EXPECT/ASSERT_EQ-style helpers on top of
// libassert's expression-decomposing ASSERT. These mirror typical gtest/catch
// ergonomics without losing libassert's diagnostics.

#ifndef GENTEST_NO_EXPECT_MACROS

#define EXPECT(expr, ...) ::gentest::libassert_integration::with_nonfatal([&] { ASSERT((expr), ##__VA_ARGS__); })

#define EXPECT_EQ(lhs, rhs, ...) ::gentest::libassert_integration::with_nonfatal([&] { ASSERT(((lhs) == (rhs)), ##__VA_ARGS__); })

#define EXPECT_NE(lhs, rhs, ...) ::gentest::libassert_integration::with_nonfatal([&] { ASSERT(((lhs) != (rhs)), ##__VA_ARGS__); })

#endif // GENTEST_NO_EXPECT_MACROS

#ifndef GENTEST_NO_ASSERT_EQ_MACROS

#define ASSERT_EQ(lhs, rhs, ...) ASSERT(((lhs) == (rhs)), ##__VA_ARGS__)
#define ASSERT_NE(lhs, rhs, ...) ASSERT(((lhs) != (rhs)), ##__VA_ARGS__)

#endif // GENTEST_NO_ASSERT_EQ_MACROS
