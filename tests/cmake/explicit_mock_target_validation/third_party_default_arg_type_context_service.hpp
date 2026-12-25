#pragma once

#include <string_view>

#define FIXTURE_DEFAULT_ARG(value) (value)

namespace fixture::validation {

using namespace std::string_view_literals;

enum class DefaultArgMode { Fast, Slow };

struct DefaultArgTypeContextService {
    struct Options {
        explicit constexpr Options(int value) : value(value) {}
        int value;
    };

    virtual ~DefaultArgTypeContextService() = default;

    virtual int size(int value = sizeof(Options))               = 0;
    virtual int alignment(int value = alignof(Options))         = 0;
    virtual int cast(Options options = static_cast<Options>(3)) = 0;

    virtual int enumerator(DefaultArgMode mode = DefaultArgMode::Slow)                 = 0;
    virtual int enum_cast(DefaultArgMode mode = static_cast<DefaultArgMode>(1))        = 0;
    virtual int macro(DefaultArgMode mode = FIXTURE_DEFAULT_ARG(DefaultArgMode::Slow)) = 0;
    virtual int literal(std::string_view name = "name"sv)                              = 0;
    virtual int private_constant(int value = kPrivate)                                 = 0;

  private:
    static constexpr int kPrivate = 3;
};

} // namespace fixture::validation
