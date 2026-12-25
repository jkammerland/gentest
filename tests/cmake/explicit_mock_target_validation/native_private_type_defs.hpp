#pragma once

namespace fixture::validation {

class PrivateTypeService {
    struct Key {};

  public:
    virtual ~PrivateTypeService()      = default;
    virtual int unlock(const Key &key) = 0;
};

} // namespace fixture::validation

namespace fixture::validation::mocks {

using PrivateTypeServiceMock = gentest::mock<PrivateTypeService>;

} // namespace fixture::validation::mocks
