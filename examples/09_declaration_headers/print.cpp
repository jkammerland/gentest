#include "print.hpp"

#include "gentest/assertions.h"

#include <array>
#include <charconv>
#include <string_view>
#include <system_error>

namespace decimal {

void writes_sign() {
    std::array<char, 8> buffer{};
    const auto          result = std::to_chars(buffer.data(), buffer.data() + buffer.size(), -42);

    gentest::require_eq(result.ec, std::errc{});
    gentest::expect_eq(std::string_view(buffer.data(), result.ptr), "-42");
}

} // namespace decimal
