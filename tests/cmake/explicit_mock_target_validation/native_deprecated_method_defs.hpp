#pragma once

#include "gentest/mock.h"

namespace fixture {

struct Journal {
    virtual ~Journal()                           = default;
    [[deprecated]] virtual int append(int value) = 0;
};

using JournalMock = gentest::mock<Journal>;

} // namespace fixture
