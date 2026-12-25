#include "library_cases.hpp"

#include <cstdio>
#include <string_view>

namespace store {

struct Settings {
    int retries = 3;
};

} // namespace store

namespace {

int uses = 0;
int port = 0;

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

// Registration must not need type information, which the library keeps to itself.
bool uses_library_class() {
    store::register_fixture<store::Server>("store::Server");
    auto test    = store::use_case("store/server");
    test.fixture = "store::Server";
    test.fn      = +[](void *fixture) { port = static_cast<store::Server *>(fixture)->port; };

    const char *args[]{"consumer"};
    return gentest::run_cases({&test, 1}, args) == 0 && port == 1;
}

// A conflict fails every later run of the process, even without a case that uses the fixture.
bool reports_conflict() {
    auto test             = store::use_case("store/free");
    test.fn               = +[](void *) {};
    test.fixture          = {};
    test.fixture_lifetime = gentest::FixtureLifetime::None;

    const char *args[]{"consumer"};
    return gentest::run_cases({&test, 1}, args) == 1;
}

// Private types with equal names are different fixtures.
bool rejects_private_fixture() {
    store::register_fixture<store::PrivateFixture>("store::PrivateFixture");
    register_library_private_fixture();
    return reports_conflict();
}

bool rejects_other_layout() {
    store::register_fixture<store::Settings>("store::Settings");
    register_library_settings();
    return reports_conflict();
}

} // namespace

int main(int argc, char **argv) {
    const std::string_view scenario = argc == 2 ? argv[1] : "";
    if (scenario == "shared") {
        return shares_fixture_with_library() && uses_library_class() ? 0 : 1;
    }
    if (scenario == "private") {
        return rejects_private_fixture() ? 0 : 1;
    }
    if (scenario == "layout") {
        return rejects_other_layout() ? 0 : 1;
    }
    return 2;
}
