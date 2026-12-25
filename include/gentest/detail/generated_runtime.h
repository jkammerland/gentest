#pragma once

// Unstable generated-code support contract. Generated registration wrappers and
// generated-like regression TUs include this when they need fixture binding,
// shared-fixture registration/lookup, and case registration in one place.

#include "gentest/async.h"
#include "gentest/detail/fixture_api.h"
#include "gentest/detail/fixture_storage.h"
#include "gentest/detail/registration_runtime.h"
#include "gentest/detail/runtime_support.h"

#include <exception>
#include <memory>
#include <string>
#include <string_view>
#include <type_traits>
#include <typeinfo>
#include <utility>

namespace gentest::detail {

enum class SharedFixtureScope {
    Suite,
    Global,
};

using SharedFixtureCreateFn = std::shared_ptr<void> (*)(std::string_view suite, std::string &error);
using SharedFixturePhaseFn  = void (*)(void *instance, std::string &error);

// Runtime registry entry points used by generated shared-fixture bindings.
// Equal callbacks or an equal type make a repeated registration the same fixture.
GENTEST_RUNTIME_API void register_shared_fixture(SharedFixtureScope scope, std::string_view suite, std::string_view fixture_name,
                                                 SharedFixtureCreateFn create, SharedFixturePhaseFn setup, SharedFixturePhaseFn teardown,
                                                 const std::type_info *type = nullptr);

GENTEST_RUNTIME_API std::shared_ptr<void> get_shared_fixture(SharedFixtureScope scope, std::string_view suite,
                                                             std::string_view fixture_name, std::string &error);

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
        (void)gentest::detail::run_async_task_blocking(static_cast<Fixture *>(instance)->setUp(), "fixture async setup", error);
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
        (void)gentest::detail::run_async_task_blocking(static_cast<Fixture *>(instance)->tearDown(), "fixture async teardown", error);
    } else if constexpr (std::is_base_of_v<gentest::FixtureTearDown, Fixture>) {
        if (!instance) {
            error = "instance missing";
            return;
        }
        static_cast<Fixture *>(instance)->tearDown();
    }
}

// An executable and a shared library can each have their own copy of the callbacks for one fixture type.
template <typename Fixture> inline const std::type_info *shared_fixture_type() {
#if defined(__clang__)
#if __has_feature(cxx_rtti)
    return &typeid(Fixture);
#else
    return nullptr;
#endif
#elif defined(__GXX_RTTI) || defined(_CPPRTTI)
    return &typeid(Fixture);
#else
    return nullptr;
#endif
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
