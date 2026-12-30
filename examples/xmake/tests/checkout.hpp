#pragma once

#include "gentest/test.h"
#include "shop_mocks.hpp" // Generated from mocks.hpp.

using namespace gentest::asserts;

namespace checkout {

// The example defines shop::checkout and shop::PaymentGateway in payment.hpp.
[[gentest::test]]
inline void charges_the_total() {
    shop::mocks::PaymentGatewayMock gateway;
    gentest::expect(gateway, &shop::PaymentGateway::charge).times(1).with(250).returns(true);
    EXPECT_TRUE(shop::checkout(gateway, 250));
}

[[gentest::test]]
inline void skips_an_empty_cart() {
    shop::mocks::PaymentGatewayMock gateway;
    gentest::expect(gateway, &shop::PaymentGateway::charge).times(0);
    EXPECT_FALSE(shop::checkout(gateway, 0));
}

} // namespace checkout
