#pragma once

#include "gentest/detail/runtime_export.h"

#include <concepts>
#include <cstdio>
#include <functional>
#include <string>
#include <type_traits>
#include <utility>

namespace gentest {

struct CapturedOutput {
    std::string stdout_text;
    std::string stderr_text;
};

namespace detail {

GENTEST_RUNTIME_API auto captureOutput(std::FILE *caller_stdout, std::FILE *caller_stderr, void *callback, void (*invoke)(void *))
    -> CapturedOutput;

} // namespace detail

// Capture the process output of a synchronous call. Nested captures on this
// thread have their own output. A capture on another thread throws.
template <typename Callback>
    requires std::invocable<Callback> && std::same_as<std::invoke_result_t<Callback>, void>
auto capture_output(Callback &&callback) -> CapturedOutput {
    auto action = [&] { std::invoke(std::forward<Callback>(callback)); };
    return detail::captureOutput(stdout, stderr, &action, [](void *state) { (*static_cast<decltype(action) *>(state))(); });
}

} // namespace gentest
