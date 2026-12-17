module;
#include <chrono>

export module fallback;

import gentest;

// This expression needs <chrono> in the generated importer.
export [[using gentest: test, parameters(delay, std::chrono::milliseconds{7})]] void check_delay(std::chrono::milliseconds delay) {
    gentest::expect_eq(delay.count(), 7);
}
