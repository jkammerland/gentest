#pragma once

#ifndef GENTEST_PRIVATE_CBOR_TAGS_DEBUG
#define GENTEST_PRIVATE_CBOR_TAGS_DEBUG 0
#endif

#ifndef GENTEST_PRIVATE_CBOR_TAGS_STL_ONLY
#define GENTEST_PRIVATE_CBOR_TAGS_STL_ONLY 0
#endif

#ifndef GENTEST_PRIVATE_CBOR_TAGS_USE_STD_REFLECTION
#define GENTEST_PRIVATE_CBOR_TAGS_USE_STD_REFLECTION 0
#endif

#ifndef GENTEST_PRIVATE_CBOR_TAGS_USE_BOOST_PFR_NAMES
#define GENTEST_PRIVATE_CBOR_TAGS_USE_BOOST_PFR_NAMES 0
#endif

#ifndef GENTEST_PRIVATE_CBOR_TAGS_USE_MAGIC_ENUM_NAMES
#define GENTEST_PRIVATE_CBOR_TAGS_USE_MAGIC_ENUM_NAMES 0
#endif

#ifndef GENTEST_PRIVATE_CBOR_TAGS_USE_STD_EXPECTED
#define GENTEST_PRIVATE_CBOR_TAGS_USE_STD_EXPECTED 0
#endif

#include <string_view>

#if GENTEST_PRIVATE_CBOR_TAGS_DEBUG == 1
#if GENTEST_PRIVATE_CBOR_TAGS_STL_ONLY == 1
#include <format>
#include <print>
#include <string>
#else
#include <fmt/format.h>
#endif
#endif

namespace gentest_private_cbor::tags::debug {
struct ConfigConstants {
    static constexpr bool debug_enabled{GENTEST_PRIVATE_CBOR_TAGS_DEBUG == 1};
};

template <typename... Args> inline constexpr void print([[maybe_unused]] std::string_view fmt, [[maybe_unused]] const Args &...args) {
#if GENTEST_PRIVATE_CBOR_TAGS_DEBUG == 1
    if constexpr (ConfigConstants::debug_enabled) {
    #if GENTEST_PRIVATE_CBOR_TAGS_STL_ONLY == 1
        std::print("{}", std::vformat(std::string(fmt), std::make_format_args(args...)));
    #else
        fmt::print(fmt::runtime(fmt), args...);
    #endif
    }
#endif
}

template <typename... Args> inline constexpr void println([[maybe_unused]] std::string_view fmt, [[maybe_unused]] const Args &...args) {
#if GENTEST_PRIVATE_CBOR_TAGS_DEBUG == 1
    if constexpr (ConfigConstants::debug_enabled) {
        print(fmt, args...);
    #if GENTEST_PRIVATE_CBOR_TAGS_STL_ONLY == 1
        std::print("\n");
    #else
        fmt::print("\n");
    #endif
    }
#endif
}

} // namespace gentest_private_cbor::tags::debug
