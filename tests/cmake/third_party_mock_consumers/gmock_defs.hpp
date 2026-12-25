#pragma once

#include "gentest/mock_fwd.h"
#include "service.hpp"

namespace fixture::third_party::mock_defs {

template <typename T> struct SelectTarget {
    using type = T;
};

template <typename T> using SelectedTarget = typename SelectTarget<T>::type;

using CalculatorTarget      = SelectedTarget<Calculator>;
using ResourceFactoryTarget = typename SelectTarget<ResourceFactory>::type;
using InheritedTarget       = typename SelectTarget<SelectedTarget<InheritedWorkflow>>::type;

} // namespace fixture::third_party::mock_defs

namespace fixture::third_party::mocks {

using CalculatorMock      = gentest::mock<mock_defs::CalculatorTarget>;
using ResourceFactoryMock = gentest::mock<mock_defs::ResourceFactoryTarget>;
using InheritedMock       = gentest::mock<mock_defs::InheritedTarget>;
using GatewayMock         = gentest::mock<Gateway>;
using CourierMock         = gentest::mock<Courier>;
using RemoteEndpointMock  = gentest::mock<RemoteEndpoint>;
using LocalEndpointMock   = gentest::mock<LocalEndpoint>;

} // namespace fixture::third_party::mocks
