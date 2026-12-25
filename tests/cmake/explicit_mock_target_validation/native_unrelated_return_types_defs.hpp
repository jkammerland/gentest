#pragma once

namespace fixture::validation {

struct IntSource {
    virtual ~IntSource() = default;
    virtual int next()   = 0;
};

struct LongSource {
    virtual ~LongSource() = default;
    virtual long next()   = 0;
};

struct UnrelatedReturnTypesService : IntSource, LongSource {};

} // namespace fixture::validation

namespace fixture::validation::mocks {

using UnrelatedReturnTypesServiceMock = gentest::mock<UnrelatedReturnTypesService>;

} // namespace fixture::validation::mocks
