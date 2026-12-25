#pragma once

#include "gentest/mock.h"
#include "types.hpp"

namespace fixture::mocks {
using SinkMock     = gentest::mock<fixture::Sink>;
using TextMock     = gentest::mock<fixture::Text>;
using WordsMock    = gentest::mock<fixture::Words>;
using PointersMock = gentest::mock<fixture::Pointers>;
using ScalarsMock  = gentest::mock<fixture::Scalars>;
} // namespace fixture::mocks
