#pragma once

#include "../payment.hpp"
#include "gentest/mock_fwd.h"

namespace shop::mocks {
using PaymentGatewayMock = gentest::mock<shop::PaymentGateway>;
} // namespace shop::mocks
