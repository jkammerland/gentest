#include "parse.hpp"

#include "gentest/assertions.h"

#include <charconv>
#include <string_view>
#include <system_error>

namespace decimal {

void reads_prefix() {
    const std::string_view input  = "42kg";
    int                    value  = 0;
    const auto             result = std::from_chars(input.data(), input.data() + input.size(), value);

    gentest::expect_eq(result.ec, std::errc{});
    gentest::expect_eq(value, 42);
    gentest::expect_eq(std::string_view(result.ptr, input.data() + input.size()), "kg");
}

} // namespace decimal
