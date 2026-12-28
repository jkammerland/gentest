// Compile-only probe driven by tests/cmake/scripts/CheckAsyncDiscardedAwaitable.cmake.
// DISCARD drops the co_await, so the helper and its checks would never run.
// DISCARD_RESULT drops the result of a bounded wait, so a timeout would pass.
#include "gentest/async.h"

namespace {
auto helper() -> gentest::awaitable<> { co_return; }

[[maybe_unused]] auto probe() -> gentest::awaitable<> {
#if defined(DISCARD)
    helper();
    co_return;
#elif defined(DISCARD_RESULT)
    co_await gentest::async::wait_for(helper(), std::chrono::milliseconds(1));
#else
    co_await helper();
    (void)co_await gentest::async::wait_for(helper(), std::chrono::milliseconds(1));
#endif
}
} // namespace
