#pragma once

#include "external.hpp"
#include "gentest/mock.h"

struct Service {
    virtual ~Service()  = default;
    virtual int value() = 0;
};

namespace mocks {
using PackageService = gentest::mock<Service>;
}
