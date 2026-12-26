#pragma once

#include "gentest/mock.h"
#include "types.hpp"

namespace fixture::mocks {
using StreamMock              = gentest::mock<fixture::IStream>;
using BothMock                = gentest::mock<fixture::IBoth>;
using InheritedServiceMock    = gentest::mock<fixture::InheritedService>;
using ServiceMock             = gentest::mock<fixture::Service>;
using PartiallyOverriddenMock = gentest::mock<fixture::PartiallyOverridden>;
using ApiMock                 = gentest::mock<fixture::Holder::Api>;
using BufferMock              = gentest::mock<fixture::Buffer>;
using OverloadsMock           = gentest::mock<fixture::Overloads>;
using NonAssignableMock       = gentest::mock<fixture::NonAssignable>;
} // namespace fixture::mocks
