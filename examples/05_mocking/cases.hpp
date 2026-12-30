#pragma once

#include "gentest/test.h"
#include "public/payment_mocks.hpp"

using namespace gentest::asserts;

namespace mocking {

// The example defines shop::Checkout and shop::PaymentGateway in payment.hpp.
[[gentest::test]]
inline void payment_succeeds() {
    shop::mocks::PaymentGatewayMock gateway;
    gentest::expect(gateway, &shop::PaymentGateway::charge).times(1).with(250).returns(true);

    shop::Checkout checkout(gateway);
    EXPECT_TRUE(checkout.pay(250));
}

[[gentest::test]]
inline void payment_declined() {
    shop::mocks::PaymentGatewayMock gateway;
    gentest::expect(gateway, &shop::PaymentGateway::charge).times(1).with(250).returns(false);

    shop::Checkout checkout(gateway);
    EXPECT_FALSE(checkout.pay(250));
}

[[using gentest: test, parameters(cents, -1, 0)]]
inline void invalid_amount(int cents) {
    shop::mocks::PaymentGatewayMock gateway;
    gentest::expect(gateway, &shop::PaymentGateway::charge).times(0);

    shop::Checkout checkout(gateway);
    EXPECT_FALSE(checkout.pay(cents));
}

} // namespace mocking
