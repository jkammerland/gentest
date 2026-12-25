#pragma once

#include "native_default_arg_type_service.hpp"

namespace fixture::validation::mocks {

using TypeDefaultArgServiceMock         = gentest::mock<TypeDefaultArgService>;
using PrivateDefaultArgServiceMock      = gentest::mock<PrivateDefaultArgService>;
using UnrepeatableDefaultArgServiceMock = gentest::mock<UnrepeatableDefaultArgService<DefaultArgToken>>;

} // namespace fixture::validation::mocks
