#pragma once

struct Basket {
    int price    = 17;
    int quantity = 2;

    int total() const { return price * quantity; }
};
