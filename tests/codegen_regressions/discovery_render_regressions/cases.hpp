#pragma once

#include "gentest/attributes.h"

#include <cstddef>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#if 0
The users' guide explains why prose in skipped text must not hide the cases below.
#endif

// A fixture type in the global namespace, used from inside a namespace that
// also sees an unrelated type with the same name.
struct DrrGlobalFixture {
    int value = 11;
};

namespace discovery_render_regressions {

namespace shadow {
struct DrrGlobalFixture {
    int value = -1;
};
} // namespace shadow

// Reference returns of types that cannot be copied or instantiated.
struct NonCopyable {
    NonCopyable()                               = default;
    NonCopyable(const NonCopyable &)            = delete;
    NonCopyable &operator=(const NonCopyable &) = delete;
};

struct Abstract {
    virtual ~Abstract()                  = default;
    [[nodiscard]] virtual int id() const = 0;
};

[[using gentest: test("returns/noncopyable_ref")]]
NonCopyable &noncopyable_ref();

[[using gentest: test("returns/abstract_ref")]]
const Abstract &abstract_ref();

/* see https://example.com/a//b */ [[using gentest: test("fixtures/global_type")]]
void global_fixture_type(DrrGlobalFixture &fixture);

struct LocalA {
    int value = 1;
};
struct [[using gentest: fixture(suite)]] SuiteB {
    int value = 2;
};
using AliasA = LocalA;

template <typename T>
[[using gentest: test("fixtures/bound"), template(T, LocalA, discovery_render_regressions::SuiteB, AliasA)]]
void bound_fixture(T &fixture) {
    if (fixture.value != 1 && fixture.value != 2) {
        throw std::runtime_error("unexpected fixture value");
    }
}

struct [[using gentest: fixture(global)]] GlobalC {
    int value = 3;
};

// Every form of parameter can take a const fixture.
[[using gentest: test("fixtures/const_local")]]
void const_local(std::shared_ptr<const LocalA> fixture, const LocalA &reference, const LocalA *pointer);
[[using gentest: test("fixtures/const_shared")]]
void const_shared(const std::shared_ptr<const SuiteB> &suite, std::shared_ptr<const GlobalC> global);

struct Members {
    template <typename T>
    [[using gentest: test("members/typed"), template(T, std::string, std::pair<std::string, int>)]]
    inline void typed() {
        (void)T{};
    }

    [[using gentest: test("members/inline_specifier")]]
    inline void inline_specifier() {}
};

[[using gentest: test("values/escapes"), parameters(text, "a\x41", "nul\0x")]]
void escapes(std::string_view text);

[[using gentest: test("values/raw_wide"), parameters(text, R"(a\n)",
                                                     "a"
                                                     "\\n")]]
void raw_wide(std::wstring_view text);

template <std::size_t N> struct FixedText {
    char value[N]{};

    consteval FixedText(const char (&text)[N]) {
        for (std::size_t i = 0; i < N; ++i) {
            value[i] = text[i];
        }
    }
};

template <FixedText Text>
[[using gentest: test("values/fixed_text"), template(Text, "abc")]]
void fixed_text() {
    static_assert(std::string_view{Text.value} == "abc");
}

template <typename T>
[[using gentest: test("values/nested_template"), template(T, std::map<int, std::vector<std::vector<int>>, std::less<>>)]]
void nested_template() {
    static_assert(std::is_same_v<T, std::map<int, std::vector<std::vector<int>>, std::less<>>>);
}

[[using gentest: test("values/zero_suffix"), range(value, 0u, 1ULL, 2u)]]
void zero_suffix(unsigned value);

[[using gentest: test("values/char_range"), range(value, 8, 1, 11)]]
void char_range(char value);

[[using gentest: test("values/char_literal"), parameters(value, 8)]]
void char_literal(char value);

[[using gentest: test("values/adjacent"), linspace(value, 9007199254740992, 9007199254740993, 2)]]
void adjacent(long long value);

[[using gentest: test("values/wide"), linspace(value, 9223372036854775807, -9223372036854775808, 3)]]
void wide(long long value);

[[using gentest: test("values/positive_half"), linspace(value, -2, 3, 3)]]
void positive_half(int value);

[[using gentest: test("values/hex_range"), range(value, 0x10, 1, 0x12)]]
void hex_range(int value);

[[using gentest: test("values/long_double_range"), range(value, 0.0, 0.25, 0.5)]]
void long_double_range(long double value);

#define DRR_UNIT_TEST        [[using gentest: test, tag("macro")]]
#define DRR_NAMED_TEST(name) [[using gentest: test("macros/" #name)]] inline void name()
#define DRR_SHARED           [[gentest::fixture(suite)]]

inline void not_a_test() { throw std::runtime_error("called an unannotated function"); }

struct DRR_SHARED SharedByMacro {
    int uses = 0;
};

DRR_UNIT_TEST inline void annotated_by_macro(SharedByMacro &shared) {
    if (++shared.uses != 1) {
        throw std::runtime_error("unexpected fixture state");
    }
}

DRR_NAMED_TEST(stringized) {}

// The target compiler expands the macros in a list that a macro writes. Codegen
// always uses Clang and would see another value.
#if defined(__clang__)
#define DRR_COMPILER 1
#else
#define DRR_COMPILER 2
#endif
#define DRR_LABEL "label"
struct Label {
    std::string_view text;
    Label(const char *value) : text(value) {}
};

// The arguments stay without parentheses, as many macros write them.
// NOLINTBEGIN(bugprone-macro-parentheses)
#define DRR_COMPILER_TEST(name, argument)                                                                                                  \
    [[using gentest: test("macros/" #name), parameters(value, DRR_COMPILER, argument + 0)]] inline void name(int value)
DRR_COMPILER_TEST(compiler_value, DRR_COMPILER) {
    if (value != DRR_COMPILER) {
        throw std::runtime_error("codegen expanded a macro for another compiler");
    }
}

#define DRR_ROW_TEST(name, number)                                                                                                         \
    [[using gentest: test("macros/" #name), parameters_pack((value, label), (-number, DRR_LABEL))]] inline void name(int value, Label label)
DRR_ROW_TEST(negated, -1) {
    if (value != 1 || label.text != "label") {
        throw std::runtime_error("unexpected value from a macro");
    }
}
// NOLINTEND(bugprone-macro-parentheses)

// No such macro exists after this header.
#define DRR_LOCAL            5
#define DRR_LOCAL_TEST(name) [[using gentest: test("macros/" #name), parameters(value, DRR_LOCAL)]] inline void name(int value)
DRR_LOCAL_TEST(local) {
    if (value != 5) {
        throw std::runtime_error("unexpected value from a macro");
    }
}
#undef DRR_LOCAL

template <class... Ts>
[[using gentest: test("values/quoted_pack"), template(Ts, (int, "std::pair<int, long>"))]]
void quoted_pack() {
    static_assert(std::is_same_v<std::tuple<Ts...>, std::tuple<int, std::pair<int, long>>>);
}

// The target's warnings apply to the generated call.
[[using gentest: test("values/float_axis"), linspace(value, 0.0, 0.2, 3)]]
void float_axis(float value);

// A literal is a better match for the unannotated overload.
void owned(const char *);
[[using gentest: test("values/owned"), parameters(text, "a/*literal*/b")]]
void owned(std::string text);

#define GENTEST_REGRESSION_INLINE inline
[[using gentest: test("values/default_tail") /*, skip("disabled")*/, parameters(first, 9)]]
GENTEST_REGRESSION_INLINE void default_tail(int first = 2, int last = 3) {
    if (first != 9 || last != 3) {
        throw std::runtime_error("unexpected bound or default argument");
    }
}
#undef GENTEST_REGRESSION_INLINE

} // namespace discovery_render_regressions
