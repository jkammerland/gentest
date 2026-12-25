#pragma once

// Unstable generated-code support contract. Generated registration wrappers and
// generated-like regression TUs include this when they need fixture binding,
// shared-fixture registration/lookup, and case registration in one place.

#include "gentest/async.h"
#include "gentest/detail/fixture_api.h"
#include "gentest/detail/fixture_storage.h"
#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/runtime_support.h"

#include <cstddef>
#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gentest::detail {

enum class SharedFixtureScope {
    Suite,
    Global,
};

using SharedFixtureCreateFn = std::shared_ptr<void> (*)(std::string_view suite, std::string &error);
using SharedFixturePhaseFn  = void (*)(void *instance, std::string &error);

// Tells fixture types with one name apart. It needs neither RTTI nor a symbol of
// the type, which the library that defines the type can keep to itself.
struct SharedFixtureType {
    std::size_t size      = 0; // Zero if only the callbacks identify the fixture.
    std::size_t alignment = 0;
    const void *image     = nullptr; // Differs between the executable and each shared library.
};

// Runtime registry entry points used by generated shared-fixture bindings.
// A repeated registration of a type is the same fixture, also from another image.
GENTEST_RUNTIME_API void register_shared_fixture(SharedFixtureScope scope, std::string_view suite, std::string_view fixture_name,
                                                 SharedFixtureCreateFn create, SharedFixturePhaseFn setup, SharedFixturePhaseFn teardown,
                                                 SharedFixtureType type = {});

GENTEST_RUNTIME_API std::shared_ptr<void> get_shared_fixture(SharedFixtureScope scope, std::string_view suite,
                                                             std::string_view fixture_name, std::string &error);

// Runs an async hook under the name of the current fixture phase, which includes the fixture.
GENTEST_RUNTIME_API void run_shared_fixture_hook(awaitable<void> hook, std::string &error);

namespace detail_internal {

enum class SharedFixtureAllocationMode {
    Suite,
    Global,
};

template <typename Fixture, SharedFixtureAllocationMode Mode>
inline std::shared_ptr<void> shared_fixture_create_impl(std::string_view suite, std::string &error) {
    auto       handle = FixtureHandle<Fixture>::empty();
    const bool ok     = [&] {
        if constexpr (Mode == SharedFixtureAllocationMode::Global && kHasGentestAllocate<Fixture>) {
            return handle.init();
        } else {
            return handle.init(suite);
        }
    }();
    if (!ok) {
        error = "returned null";
        return {};
    }
    return handle.shared();
}

template <typename Fixture> inline std::shared_ptr<void> shared_fixture_create_suite(std::string_view suite, std::string &error) {
    return shared_fixture_create_impl<Fixture, SharedFixtureAllocationMode::Suite>(suite, error);
}

template <typename Fixture> inline std::shared_ptr<void> shared_fixture_create_global(std::string_view suite, std::string &error) {
    return shared_fixture_create_impl<Fixture, SharedFixtureAllocationMode::Global>(suite, error);
}

template <typename Fixture> inline void shared_fixture_setup(void *instance, std::string &error) {
    if constexpr (std::is_base_of_v<gentest::AsyncFixtureSetup, Fixture>) {
        if (!instance) {
            error = "instance missing";
            return;
        }
        run_shared_fixture_hook(static_cast<Fixture *>(instance)->setUp(), error);
    } else if constexpr (std::is_base_of_v<gentest::FixtureSetup, Fixture>) {
        if (!instance) {
            error = "instance missing";
            return;
        }
        static_cast<Fixture *>(instance)->setUp();
    }
}

template <typename Fixture> inline void shared_fixture_teardown(void *instance, std::string &error) {
    if constexpr (std::is_base_of_v<gentest::AsyncFixtureTearDown, Fixture>) {
        if (!instance) {
            error = "instance missing";
            return;
        }
        run_shared_fixture_hook(static_cast<Fixture *>(instance)->tearDown(), error);
    } else if constexpr (std::is_base_of_v<gentest::FixtureTearDown, Fixture>) {
        if (!instance) {
            error = "instance missing";
            return;
        }
        static_cast<Fixture *>(instance)->tearDown();
    }
}

// Each image has its own copy.
#if !defined(_WIN32)
__attribute__((visibility("hidden")))
#endif
inline constexpr char shared_fixture_image = 0;

template <typename Fixture> constexpr bool is_in_unnamed_namespace() {
#if defined(_MSC_VER) && !defined(__clang__)
    constexpr std::string_view signature = __FUNCSIG__;
#else
    constexpr std::string_view signature = __PRETTY_FUNCTION__;
#endif
    // As spelled by Clang, GCC and MSVC.
    return signature.find("(anonymous namespace)") != std::string_view::npos || signature.find("{anonymous}") != std::string_view::npos ||
           signature.find("`anonymous") != std::string_view::npos;
}

// Two files can each have a type with one name in an unnamed namespace. Only the callbacks tell those apart.
template <typename Fixture> constexpr SharedFixtureType shared_fixture_type() {
    if constexpr (is_in_unnamed_namespace<Fixture>()) {
        return {};
    } else {
        return {.size = sizeof(Fixture), .alignment = alignof(Fixture), .image = &shared_fixture_image};
    }
}

} // namespace detail_internal

template <typename Fixture>
inline void register_shared_fixture(SharedFixtureScope scope, std::string_view suite, std::string_view fixture_name) {
    const auto create = (scope == SharedFixtureScope::Suite) ? &detail_internal::shared_fixture_create_suite<Fixture>
                                                             : &detail_internal::shared_fixture_create_global<Fixture>;
    register_shared_fixture(scope, suite, fixture_name, create, &detail_internal::shared_fixture_setup<Fixture>,
                            &detail_internal::shared_fixture_teardown<Fixture>, detail_internal::shared_fixture_type<Fixture>());
}

template <typename Fixture>
inline std::shared_ptr<Fixture> get_shared_fixture_typed(SharedFixtureScope scope, std::string_view suite, std::string_view fixture_name,
                                                         std::string &error) {
    auto raw = get_shared_fixture(scope, suite, fixture_name, error);
    return std::static_pointer_cast<Fixture>(raw);
}

} // namespace gentest::detail
