#pragma once

#include "gentest/test.h"

#include <string>

using namespace gentest::asserts;

namespace hello {

[[gentest::test]]
inline void greeting() {
    std::string message = "hello";
    message += " gentest";
    EXPECT_EQ(message, "hello gentest");
}

} // namespace hello
