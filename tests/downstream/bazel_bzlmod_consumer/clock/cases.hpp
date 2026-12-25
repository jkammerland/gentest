#pragma once

#include "clock_mocks.hpp"
#include "gentest/assertions.h"

namespace clock_api {

[[using gentest: test("clock/mocked")]]
inline void mocked_clock() {
    mocks::ClockMock clock;
    gentest::expect(clock, &Clock::now).times(1).returns(42);
    gentest::asserts::EXPECT_EQ(clock.now(), 42);
}

} // namespace clock_api
