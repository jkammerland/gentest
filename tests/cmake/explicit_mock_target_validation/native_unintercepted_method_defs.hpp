#pragma once

#include "gentest/mock.h"

namespace fixture {

struct ServiceBase {
    virtual ~ServiceBase() = default;
    int close() { return 7; }
};

struct Service : ServiceBase {
    virtual int open() = 0;
};

using ServiceMock = gentest::mock<Service>;

} // namespace fixture
