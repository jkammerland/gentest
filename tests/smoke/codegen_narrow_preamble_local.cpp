#include "gentest/attributes.h"

namespace smoke::narrow_preamble {

struct Basket {
    int items = 0;
};

[[using gentest: test, parameters(quantity, 1, 2)]]
void add(Basket &basket, int quantity) {
    basket.items += quantity;
}

template <class T>
[[using gentest: test, template(T, int, long)]]
void typed() {}

} // namespace smoke::narrow_preamble
