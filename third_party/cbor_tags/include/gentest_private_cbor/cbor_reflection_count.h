#pragma once

#include "gentest_private_cbor/cbor_concepts.h"
#include "gentest_private_cbor/cbor_reflection_config.h"

#include <tuple>
#include <type_traits>

namespace gentest_private_cbor::tags::detail {

#if GENTEST_PRIVATE_CBOR_TAGS_HAS_STD_REFLECTION || GENTEST_PRIVATE_CBOR_TAGS_HAS_BOOST_PFR_NAMES

template <typename T>
    requires IsAggregate<T> || IsTuple<T>
constexpr auto aggregate_binding_count = []() consteval {
    using type = std::remove_cvref_t<T>;
    if constexpr (IsTuple<type>) {
        return std::tuple_size_v<type>;
#if GENTEST_PRIVATE_CBOR_TAGS_HAS_STD_REFLECTION
    } else {
        return std::meta::nonstatic_data_members_of(^^type, std::meta::access_context::current()).size();
#else
    } else {
        return boost::pfr::tuple_size_v<type>;
#endif
    }
}();

#endif
} // namespace gentest_private_cbor::tags::detail
