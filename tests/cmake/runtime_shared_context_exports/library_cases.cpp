#include "library_cases.hpp"

#include <string>

namespace store {

Server::Server()  = default;
Server::~Server() = default;
void Server::setUp() { port = 1; }

// The executable has an unrelated type with this name.
struct Settings {
    std::string path;
};

} // namespace store

gentest::Case library_case() {
    store::register_fixture<store::Fixture>("store::Fixture");
    return store::use_case("store/library");
}

void register_library_private_fixture() { store::register_fixture<store::PrivateFixture>("store::PrivateFixture"); }

void register_library_settings() { store::register_fixture<store::Settings>("store::Settings"); }
