#pragma once

#include "gentest/detail/runtime_hooks.h"
#include "gentest/format_value.h"

#include <cstddef>
#include <cstdio>
#include <exception>
#include <fmt/format.h>
#include <memory>
#include <optional>
#include <source_location>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gentest::detail {

template <typename T> inline std::string to_string_fallback(const T &v) { return ::gentest::format_value(v); }

// Keep path normalization and diagnostic prefix formatting in the runtime.
GENTEST_RUNTIME_API std::string trim_source_path(std::string_view file);
GENTEST_RUNTIME_API std::string loc_to_string(const std::source_location &loc);
GENTEST_RUNTIME_API std::string failure_site_text(std::string_view label, const std::source_location &loc);
GENTEST_RUNTIME_API std::string failure_text(std::string_view label, const std::source_location &loc, std::string_view message = {});

template <typename... Args>
inline std::string format_failure_text(std::string_view label, const std::source_location &loc, fmt::format_string<Args...> format_string,
                                       Args &&...args) {
    std::string out = failure_site_text(label, loc);
    out.append(": ");
    out.append(fmt::format(format_string, std::forward<Args>(args)...));
    return out;
}

template <typename L, typename R>
inline std::string comparison_failure_text(std::string_view label, const std::source_location &loc, std::string_view message, const L &lhs,
                                           const R &rhs) {
    std::string out = failure_text(label, loc, message);
    out.append(message.empty() ? ": lhs=" : "; lhs=");
    out.append(to_string_fallback(lhs));
    out.append(", rhs=");
    out.append(to_string_fallback(rhs));
    out.append(comparison_mismatch(lhs, rhs));
    return out;
}

GENTEST_RUNTIME_API void record_supervised_failure(std::string_view message);
GENTEST_RUNTIME_API void record_failure(std::string msg, const std::source_location &loc);
GENTEST_RUNTIME_API void record_failure_at(std::string msg, std::string file, unsigned line);
GENTEST_RUNTIME_API void finish_fatal_temporary_directories() noexcept;

[[noreturn]] inline void terminate_no_exceptions_fatal(std::string_view origin) {
    ::gentest::detail::run_noexceptions_fatal_hook();
    ::gentest::detail::finish_fatal_temporary_directories();
    (void)std::fputs("gentest: exceptions are disabled; terminating after fatal assertion", stderr);
    if (!origin.empty()) {
        (void)std::fputs(" (origin: ", stderr);
        (void)std::fwrite(origin.data(), 1, origin.size(), stderr);
        (void)std::fputs(")", stderr);
    }
    (void)std::fputs(".\n", stderr);
    (void)std::fflush(stderr);
    std::terminate();
}

[[noreturn]] GENTEST_RUNTIME_API void terminate_after_assertion(std::string_view origin, std::string diagnostic,
                                                                const std::source_location &loc = {});

// A distinct non-returning sink lets static analyzers prune the failed branch
// of caller-visible assertion macros without incorrectly treating the
// conditionally returning assertion API itself as [[noreturn]].
[[noreturn]] inline void fatal_assertion(std::string_view label, std::string diagnostic, const std::source_location &loc,
                                         std::string_view origin) {
#if GENTEST_EXCEPTIONS_ENABLED
    ::gentest::detail::record_failure(std::move(diagnostic), loc);
    (void)origin;
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
    throw ::gentest::detail::recorded_assertion(std::string(label));
#else
    (void)label;
    ::gentest::detail::terminate_after_assertion(origin, std::move(diagnostic), loc);
#endif
}

[[noreturn]] GENTEST_RUNTIME_API void skip_shared_fixture_unavailable(std::string_view            reason,
                                                                      const std::source_location &loc = std::source_location::current());

// The same outcome for callers built without exceptions, which then return.
GENTEST_RUNTIME_API void block_shared_fixture_unavailable(std::string_view reason);

#if GENTEST_EXCEPTIONS_ENABLED
// Handler types for expect_throw/require_throw. A handler that an earlier one
// already covers is replaced by a type that is never thrown, so that no
// instantiation declares an unreachable handler (clang -Wexceptions).
template <int Slot> struct UnreachableThrowHandler {
    [[nodiscard]] static const char *what() noexcept { return ""; }
};

// The framework control handlers come first and cover their derived types.
template <class ExpectedT>
using ExpectedThrowHandler = std::conditional_t<std::is_base_of_v<skip_exception, ExpectedT> || std::is_base_of_v<failure, ExpectedT> ||
                                                    std::is_base_of_v<assertion, ExpectedT>,
                                                UnreachableThrowHandler<0>, ExpectedT>;

// Expecting std::exception itself already covers every std::exception.
template <class ExpectedT>
using StdExceptionThrowHandler =
    std::conditional_t<std::is_base_of_v<ExpectedT, std::exception>, UnreachableThrowHandler<1>, std::exception>;
#endif

template <class Expected, class Fn> inline void expect_throw(Fn &&fn, std::string_view expected_name, const std::source_location &loc) {
    require_owner_context("assertion/expectation called");
#if !GENTEST_EXCEPTIONS_ENABLED
    (void)fn;
    ::gentest::detail::record_failure(
        ::gentest::detail::failure_text("EXPECT_THROW", loc, "exceptions are disabled; cannot verify thrown exception"), loc);
#else
    using ExpectedT = std::remove_cvref_t<Expected>;

    // Ordinary handlers (rather than dynamic_cast on a caught std::exception)
    // keep this usable with RTTI disabled. Framework control exceptions are
    // matched first so they keep propagating unless explicitly expected.
    try {
        fn();
    } catch (const gentest::detail::skip_exception &) { throw; } catch (const gentest::failure &) {
        if constexpr (std::is_same_v<ExpectedT, gentest::failure>) {
            return;
        }
        throw;
    } catch (const gentest::assertion &) {
        if constexpr (std::is_same_v<ExpectedT, gentest::assertion>) {
            return;
        }
        throw;
    } catch (const ExpectedThrowHandler<ExpectedT> &) { return; } catch (const StdExceptionThrowHandler<ExpectedT> &err) {
        ::gentest::detail::record_failure(::gentest::detail::format_failure_text(
                                              "EXPECT_THROW", loc, "expected {} but caught std::exception: {}", expected_name, err.what()),
                                          loc);
        return;
    } catch (...) {
        ::gentest::detail::record_failure(
            ::gentest::detail::format_failure_text("EXPECT_THROW", loc, "expected {} but caught unknown exception", expected_name), loc);
        return;
    }

    ::gentest::detail::record_failure(
        ::gentest::detail::format_failure_text("EXPECT_THROW", loc, "expected {} but no exception was thrown", expected_name), loc);
#endif
}

template <class Fn> inline void expect_no_throw(Fn &&fn, const std::source_location &loc) {
    require_owner_context("assertion/expectation called");
#if !GENTEST_EXCEPTIONS_ENABLED
    fn();
    (void)loc;
#else
    try {
        fn();
    } catch (const gentest::detail::skip_exception &) { throw; } catch (const gentest::failure &) {
        throw;
    } catch (const gentest::assertion &) { throw; } catch (const std::exception &err) {
        ::gentest::detail::record_failure(
            ::gentest::detail::format_failure_text("EXPECT_NO_THROW", loc, "caught std::exception: {}", err.what()), loc);
    } catch (...) {
        ::gentest::detail::record_failure(::gentest::detail::failure_text("EXPECT_NO_THROW", loc, "caught unknown exception"), loc);
    }
#endif
}

template <class Expected, class Fn> inline void require_throw(Fn &&fn, std::string_view expected_name, const std::source_location &loc) {
    require_owner_context("assertion/expectation called");
#if !GENTEST_EXCEPTIONS_ENABLED
    (void)fn;
    ::gentest::detail::terminate_after_assertion(
        "gentest::require_throw",
        ::gentest::detail::failure_text("ASSERT_THROW", loc, "exceptions are disabled; cannot verify thrown exception"), loc);
#else
    using ExpectedT = std::remove_cvref_t<Expected>;

    // Ordinary handlers (rather than dynamic_cast on a caught std::exception)
    // keep this usable with RTTI disabled. Framework control exceptions are
    // matched first so they keep propagating unless explicitly expected.
    try {
        fn();
    } catch (const gentest::detail::skip_exception &) { throw; } catch (const gentest::failure &) {
        if constexpr (std::is_same_v<ExpectedT, gentest::failure>) {
            return;
        }
        throw;
    } catch (const gentest::assertion &) {
        if constexpr (std::is_same_v<ExpectedT, gentest::assertion>) {
            return;
        }
        throw;
    } catch (const ExpectedThrowHandler<ExpectedT> &) { return; } catch (const StdExceptionThrowHandler<ExpectedT> &err) {
        ::gentest::detail::record_failure(::gentest::detail::format_failure_text(
                                              "ASSERT_THROW", loc, "expected {} but caught std::exception: {}", expected_name, err.what()),
                                          loc);
        // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
        throw gentest::detail::recorded_assertion("ASSERT_THROW");
    } catch (...) {
        ::gentest::detail::record_failure(
            ::gentest::detail::format_failure_text("ASSERT_THROW", loc, "expected {} but caught unknown exception", expected_name), loc);
        // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
        throw gentest::detail::recorded_assertion("ASSERT_THROW");
    }

    ::gentest::detail::record_failure(
        ::gentest::detail::format_failure_text("ASSERT_THROW", loc, "expected {} but no exception was thrown", expected_name), loc);
    // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
    throw gentest::detail::recorded_assertion("ASSERT_THROW");
#endif
}

template <class Fn> inline void require_no_throw(Fn &&fn, const std::source_location &loc) {
    require_owner_context("assertion/expectation called");
#if !GENTEST_EXCEPTIONS_ENABLED
    fn();
    (void)loc;
#else
    try {
        fn();
    } catch (const gentest::detail::skip_exception &) { throw; } catch (const gentest::failure &) {
        throw;
    } catch (const gentest::assertion &) { throw; } catch (const std::exception &err) {
        ::gentest::detail::record_failure(
            ::gentest::detail::format_failure_text("ASSERT_NO_THROW", loc, "caught std::exception: {}", err.what()), loc);
        // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
        throw gentest::detail::recorded_assertion("ASSERT_NO_THROW");
    } catch (...) {
        ::gentest::detail::record_failure(::gentest::detail::failure_text("ASSERT_NO_THROW", loc, "caught unknown exception"), loc);
        // NOLINTNEXTLINE(bugprone-std-exception-baseclass): framework control signal bypasses std::exception handlers.
        throw gentest::detail::recorded_assertion("ASSERT_NO_THROW");
    }
#endif
}

} // namespace gentest::detail
