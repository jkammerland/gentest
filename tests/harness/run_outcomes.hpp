#pragma once
#include "gentest/attributes.h"
#include "gentest/harness.h"

namespace harness_run_outcomes {
[[gentest::test("harness/run/skip")]] auto      skip() -> gentest::awaitable<>;
[[gentest::test("harness/run/blocked")]] auto   blocked() -> gentest::awaitable<>;
[[gentest::test("harness/run/assertion")]] auto assertion() -> gentest::awaitable<>;
[[gentest::test("harness/run/failure")]] auto   failure() -> gentest::awaitable<>;
[[gentest::test("harness/run/combined")]] void  combined();
} // namespace harness_run_outcomes
