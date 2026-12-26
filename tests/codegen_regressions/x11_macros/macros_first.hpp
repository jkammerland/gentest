#pragma once

// Before every gentest header. The public headers must not expand the macros.
#include "gentest/async.h"
#include "gentest/bench_util.h"
#include "gentest/benchmark.h"
#include "gentest/context.h"
#include "gentest/fixture.h"
#include "gentest/log_sink.h"
#include "gentest/mock.h"
#include "gentest/process.h"
#include "gentest/record.h"
#include "gentest/registry.h"
#include "gentest/runner.h"
#include "gentest/test.h"
#include "x11_stand_in.h"

namespace x11_macros {

[[using gentest: test("macros_first")]]
inline void macros_first() {
    gentest::asserts::EXPECT_EQ(None, 0L);
}

} // namespace x11_macros
