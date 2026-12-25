#include "library_cases.hpp"

#include <cstdio>

namespace {

int uses = 0;

void read_uses(void *fixture) { uses = static_cast<store::Fixture *>(fixture)->uses; }

// The library and the executable use one instance of their common fixture.
bool shares_fixture_with_library() {
    store::register_fixture<store::Fixture>("store::Fixture");
    auto reader = store::use_case("store/read_uses");
    reader.fn   = &read_uses;

    // Cases run in name order.
    const gentest::Case cases[]{store::use_case("store/executable"), library_case(), reader};
    const char         *args[]{"consumer"};
    return gentest::run_cases(cases, args) == 0 && uses == 2;
}

// Private types with equal names are different fixtures.
bool rejects_private_fixture() {
    store::register_fixture<store::PrivateFixture>("store::PrivateFixture");
    register_library_private_fixture();

    const auto  test = store::use_case("store/executable");
    const char *args[]{"consumer"};
    return gentest::run_cases({&test, 1}, args) == 1;
}

} // namespace

int main() {
    if (!shares_fixture_with_library()) {
        std::fputs("the library and the executable did not share a fixture\n", stderr);
        return 1;
    }
    if (!rejects_private_fixture()) {
        std::fputs("two private fixture types were taken for one\n", stderr);
        return 1;
    }
    return 0;
}
