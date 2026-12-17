export module public_module_surface.local_cases;

import gentest;

export namespace public_module_surface::local_cases {

struct Basket : gentest::FixtureSetup, gentest::FixtureTearDown {
    int  items = 0;
    void setUp() override { items = 1; }
    void tearDown() override {
        gentest::expect_eq(items, 2);
        items = 3;
    }
    ~Basket() override { gentest::expect_eq(items, 3); }
};

[[using gentest: test, parameters(quantity, 1, 2)]]
void add(Basket &basket, int quantity) {
    gentest::expect_eq(basket.items * quantity, quantity);
    ++basket.items;
}

} // namespace public_module_surface::local_cases
