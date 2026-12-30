#pragma once

namespace shop {

struct PaymentGateway {
    virtual ~PaymentGateway()      = default;
    virtual bool charge(int cents) = 0;
};

// The code under test: charge the customer, but never for an empty cart.
inline bool checkout(PaymentGateway &gateway, int cents) { return cents > 0 && gateway.charge(cents); }

} // namespace shop
