#pragma once

#include "gentest/mock.h"

struct Api {
    virtual ~Api()                = default;
    virtual int            read() = 0;
    template <class T> int supported(T value) { return value; }
#if defined(TEST_CONSTRAINED)
    template <class T>
        requires(sizeof(T) > 1)
    int omitted(T value) {
        return value;
    }
#else
    template <class T> auto omitted(T value) { return value; }
#endif
};

using ApiMock = gentest::mock<Api>;
