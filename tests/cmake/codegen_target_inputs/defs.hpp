#pragma once

#include "gentest/mock.h"

struct Named {
    virtual ~Named()   = default;
    virtual int name() = 0;
};

namespace mocks {
using Named = gentest::mock<::Named>;
}
