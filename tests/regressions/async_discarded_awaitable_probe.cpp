// Compile-only probe driven by tests/cmake/scripts/CheckAsyncDiscardedAwaitable.cmake.
// DISCARD drops the co_await, so the helper and its checks would never run.
#include "gentest/async.h"

namespace {
auto helper() -> gentest::awaitable<> { co_return; }

[[maybe_unused]] auto probe() -> gentest::awaitable<> {
#if defined(DISCARD)
    helper();
    co_return;
#else
    co_await helper();
#endif
}
} // namespace
