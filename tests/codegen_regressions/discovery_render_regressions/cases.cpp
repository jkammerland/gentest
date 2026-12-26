#include "cases.hpp"

#include "gentest/runner.h"

#include <limits>
#include <utility>

namespace discovery_render_regressions {

using namespace gentest::asserts;

namespace {

struct Concrete final : Abstract {
    [[nodiscard]] int id() const override { return 7; }
};

} // namespace

NonCopyable &noncopyable_ref() {
    static NonCopyable instance;
    return instance;
}

const Abstract &abstract_ref() {
    static const Concrete instance;
    return instance;
}

void global_fixture_type(DrrGlobalFixture &fixture) { EXPECT_EQ(fixture.value, 11); }

void const_local(std::shared_ptr<const LocalA> fixture, const LocalA &reference, const LocalA *pointer) {
    const auto owner = std::move(fixture);
    EXPECT_EQ(owner->value, 1);
    EXPECT_EQ(reference.value, 1);
    EXPECT_EQ(pointer->value, 1);
}

void const_shared(const std::shared_ptr<const SuiteB> &suite, std::shared_ptr<const GlobalC> global) {
    const auto owner = std::move(global);
    EXPECT_EQ(suite->value, 2);
    EXPECT_EQ(owner->value, 3);
}

void escapes(std::string_view text) {
    // "a\x41" is two characters; "nul\0x" is a C string that ends at the NUL.
    EXPECT_TRUE(text == "aA" || text == "nul");
}

void raw_wide(std::wstring_view text) { EXPECT_TRUE(text == L"a\\n"); }

void zero_suffix(unsigned value) { EXPECT_TRUE(value <= 2u); }

void char_range(char value) { EXPECT_TRUE(value >= 8 && value <= 11); }

void char_literal(char value) { EXPECT_EQ(value, '8'); }

void adjacent(long long value) { EXPECT_TRUE(value == 9007199254740992LL || value == 9007199254740993LL); }

void wide(long long value) {
    EXPECT_TRUE(value == std::numeric_limits<long long>::max() || value == -1 || value == std::numeric_limits<long long>::min());
}

void positive_half(int value) { EXPECT_TRUE(value == -2 || value == 1 || value == 3); }

void hex_range(int value) { EXPECT_TRUE(value >= 16 && value <= 18); }

void long_double_range(long double value) { EXPECT_TRUE(value == 0.0L || value == 0.25L || value == 0.5L); }

void float_axis(float value) { EXPECT_TRUE(value == 0.0F || value == static_cast<float>(0.1) || value == static_cast<float>(0.2)); }

void owned(const char *) { throw std::runtime_error("called borrowed overload"); }

void owned(std::string text) {
    text += '!';
    EXPECT_EQ(text, "a/*literal*/b!");
}

} // namespace discovery_render_regressions
