#include "library_cases.hpp"

gentest::Case library_case() {
    store::register_fixture<store::Fixture>("store::Fixture");
    return store::use_case("store/library");
}

void register_library_private_fixture() { store::register_fixture<store::PrivateFixture>("store::PrivateFixture"); }
