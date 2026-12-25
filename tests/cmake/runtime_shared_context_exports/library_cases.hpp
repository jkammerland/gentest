#pragma once

#include "gentest/detail/generated_runtime.h"
#include "gentest/runner.h"

#include <string_view>

#if !defined(_WIN32)
#define LIBRARY_CASES_API __attribute__((visibility("default")))
#elif defined(LIBRARY_CASES_BUILD)
#define LIBRARY_CASES_API __declspec(dllexport)
#else
#define LIBRARY_CASES_API __declspec(dllimport)
#endif

namespace store {

struct Fixture {
    int uses = 0;
};

namespace {
struct PrivateFixture {};
} // namespace

inline void use(void *fixture) { static_cast<Fixture *>(fixture)->uses++; }

inline gentest::Case use_case(std::string_view name) {
    return {.name             = name,
            .fn               = &use,
            .file             = __FILE__,
            .line             = __LINE__,
            .fixture          = "store::Fixture",
            .fixture_lifetime = gentest::FixtureLifetime::MemberGlobal,
            .suite            = "store"};
}

template <typename Type> void register_fixture(std::string_view name) {
    gentest::detail::register_shared_fixture<Type>(gentest::detail::SharedFixtureScope::Global, "", name);
}

} // namespace store

// The library's own copies of the callbacks and of the private type.
LIBRARY_CASES_API gentest::Case library_case();
LIBRARY_CASES_API void          register_library_private_fixture();
