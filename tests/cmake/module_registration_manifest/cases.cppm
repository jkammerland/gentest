module;

#include <coroutine>
#include <cstdlib>
#include <memory>

export module gentest.story034.module_registration;

import gentest;

export {

    [[using gentest: test("module_registration/export_block")]]
    void export_block_case() {}
}

export [[using gentest: test("module_registration/explicit_export")]] void explicit_export_case() {}

namespace story034_module_registration_detail {

struct AliasFixture : gentest::FixtureSetup {
    void setUp() override { value = 11; }
    int  value = 0;
};

template <typename T> struct AliasTemplateFixture : gentest::FixtureSetup {
    void setUp() override { value = T{13}; }
    T    value{};
};

} // namespace story034_module_registration_detail

namespace story034_module_registration {

// The exponent and suffix in numeric_literals must not name these private constants.
inline constexpr int e = 2;
inline constexpr int u = 3;

// An unqualified lookup for make would find this private name.
inline constexpr int make = 0;

struct [[using gentest: fixture(suite)]] HiddenSharedFixture : gentest::FixtureSetup {
    void setUp() override { value = 19; }
    int  value = 0;
};

} // namespace story034_module_registration

export namespace story034_module_registration {

using AliasFixture                               = story034_module_registration_detail::AliasFixture;
template <typename T> using AliasTemplateFixture = story034_module_registration_detail::AliasTemplateFixture<T>;
using SharedFixtureAlias                         = HiddenSharedFixture;
using ExportedTemplateArgument                   = story034_module_registration_detail::AliasFixture;

enum class EnumFixture { Default };

struct Fixture : gentest::FixtureSetup {
    void setUp() override { value = 7; }
    int  value = 0;
};

[[using gentest: test("module_registration/exported_fixture")]]
void exported_fixture(Fixture &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.value, 7);
}

[[using gentest: test("module_registration/exported_redeclaration")]]
void exported_redeclaration(Fixture &fixture);

[[using gentest: test("module_registration/exported_alias_fixture")]]
void exported_alias_fixture(AliasFixture &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.value, 11);
}

[[using gentest: test("module_registration/exported_alias_template_fixture")]]
void exported_alias_template_fixture(AliasTemplateFixture<int> &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.value, 13);
}

[[using gentest: test("module_registration/exported_enum_fixture")]]
void exported_enum_fixture(EnumFixture &fixture) {
    gentest::asserts::EXPECT_EQ(fixture, EnumFixture::Default);
}

[[using gentest: test("module_registration/exported_shared_fixture_alias")]]
void exported_shared_fixture_alias(SharedFixtureAlias &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.value, 19);
}

[[using gentest: test("module_registration/builtin_fixture")]]
void builtin_fixture(int &fixture) {
    gentest::asserts::EXPECT_EQ(fixture, 0);
}

[[using gentest: test("module_registration/exported_parameters"), parameters(value, 1, 2)]]
void exported_parameters(int value) {
    gentest::asserts::EXPECT_TRUE(value == 1 || value == 2);
}

[[using gentest: test("module_registration/numeric_literals"), parameters(fraction, 1e-3), parameters(count, 42u)]]
void numeric_literals(double fraction, unsigned count) {
    gentest::asserts::EXPECT_EQ(fraction, 0.001);
    gentest::asserts::EXPECT_EQ(count, 42u);
}

namespace values {

template <typename T> constexpr T make() { return T{1}; }

struct Value {
    int n;
};
constexpr int operator+(Value lhs, Value rhs) { return lhs.n + rhs.n; }

} // namespace values

[[using gentest: test("module_registration/qualified_template"), parameters(value, values::template make<int>())]]
void qualified_template(int value) {
    gentest::asserts::EXPECT_EQ(value, 1);
}

[[using gentest: test("module_registration/qualified_operator"),
  parameters(value, values::operator+(values::Value{1}, values::Value{2}))]] void qualified_operator(int value) {
    gentest::asserts::EXPECT_EQ(value, 3);
}

inline int evaluations = 0;
inline int next_value() { return ++evaluations; }

struct FieldValue {
    int value;
};
struct Row {
    FieldValue first, second;
};

// The registration importer can name both field types through the public records.
class Api {
    using Code   = FieldValue;
    using Owner  = Row;
    using Result = Code Owner::*const (&)[2];
    friend Result       overloaded(short);
};

#define GENTEST_REGRESSION_INLINE inline
[[using gentest: test("module_registration/short_body") /*, skip("disabled")*/, parameters(value, next_value())]]
GENTEST_REGRESSION_INLINE auto overloaded(short value) -> Api::Result {
    gentest::asserts::EXPECT_EQ(value, 1);
    gentest::asserts::EXPECT_EQ(evaluations, 1);
    evaluations                                = 0;
    static constexpr FieldValue Row::*result[] = {&Row::first, &Row::second};
    return result;
}
#undef GENTEST_REGRESSION_INLINE

void overloaded(int) { gentest::fail("selected the int overload"); }

[[gentest::test("module_registration/commented_death"), /* ordinary comment */ gentest::death]]
void commented_death() {
    std::abort();
}

template <typename T>
[[using gentest: test("module_registration/exported_template"), template(T, int, long)]]
void exported_template() {
    gentest::asserts::EXPECT_TRUE(sizeof(T) >= sizeof(int));
}

template <typename T>
[[using gentest: test("module_registration/exported_template_alias_binding"), template(T, ExportedTemplateArgument)]]
void exported_template_alias_binding() {
    gentest::asserts::EXPECT_TRUE(sizeof(T) > 0);
}

[[using gentest: test("module_registration/exported_async")]]
gentest::awaitable<void> exported_async();

[[using gentest: bench("module_registration/exported_bench")]]
void exported_bench() {}

[[using gentest: jitter("module_registration/exported_jitter")]]
void exported_jitter() {}

inline namespace binding {
inline int module_input(long) { std::_Exit(23); }

[[using gentest: test("module_registration/death_input"), death]]
void death_input(int = module_input(0)) {}

inline int module_input(int) { return 99; }
} // namespace binding

namespace blocked_scope {

struct [[using gentest: fixture(suite)]] NullSuiteFixture {
    static std::unique_ptr<NullSuiteFixture> gentest_allocate() {
        if (std::getenv("GENTEST_STORY034_BLOCKED_FIXTURE") != nullptr) {
            return {};
        }
        return std::make_unique<NullSuiteFixture>();
    }
};

[[using gentest: test("module_registration/blocked_shared_fixture")]]
void blocked_shared_fixture(NullSuiteFixture &) {}

} // namespace blocked_scope

namespace shared_scope {

struct [[using gentest: fixture(suite)]] SuiteFixture : gentest::FixtureSetup, gentest::FixtureTearDown {
    void setUp() override {
        ++setup_count;
        value = 17;
    }
    void tearDown() override { ++teardown_count; }

    int setup_count    = 0;
    int teardown_count = 0;
    int value          = 0;
};

struct [[using gentest: fixture(global)]] GlobalFixture : gentest::FixtureSetup, gentest::FixtureTearDown {
    static std::unique_ptr<GlobalFixture> gentest_allocate() { return std::make_unique<GlobalFixture>(); }

    void setUp() override {
        ++setup_count;
        value = 23;
    }
    void tearDown() override { ++teardown_count; }

    int setup_count    = 0;
    int teardown_count = 0;
    int value          = 0;
};

[[using gentest: test("module_registration/exported_suite_fixture")]]
void exported_suite_fixture(SuiteFixture &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.setup_count, 1);
    gentest::asserts::EXPECT_EQ(fixture.value, 17);
}

[[using gentest: test("module_registration/exported_global_fixture")]]
void exported_global_fixture(GlobalFixture &fixture) {
    gentest::asserts::EXPECT_EQ(fixture.setup_count, 1);
    gentest::asserts::EXPECT_EQ(fixture.value, 23);
}

} // namespace shared_scope

} // namespace story034_module_registration
