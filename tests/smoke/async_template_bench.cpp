#include "gentest/async.h"

template <typename T> using Result = gentest::awaitable<T>;

template <typename T>
[[using gentest: bench("invalid"), template(T, int)]]
Result<T> async_bench() {
    co_return T{};
}
