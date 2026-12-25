#include "gentest/detail/generated_runtime.h"
#include "gentest/runner.h"

#include <memory>

namespace {

constexpr std::string_view kFixtureName = "regressions::DuplicateRegistrationFixture";

std::shared_ptr<void> create_one(std::string_view, std::string &) { return std::make_shared<int>(1); }
std::shared_ptr<void> create_two(std::string_view, std::string &) { return std::make_shared<int>(2); }

void smoke(void *) {}

gentest::Case kCases[] = {
    {
        .name             = "regressions/shared_fixture_duplicate_registration/smoke",
        .fn               = &smoke,
        .file             = __FILE__,
        .line             = 12,
        .is_benchmark     = false,
        .is_jitter        = false,
        .is_baseline      = false,
        .tags             = {},
        .requirements     = {},
        .skip_reason      = {},
        .should_skip      = false,
        .fixture          = {},
        .fixture_lifetime = gentest::FixtureLifetime::None,
        .suite            = "regressions",
    },
};

} // namespace

int main(int argc, char **argv) {
    // Two modules can each export a type with this name. Even an equal layout does not make them one fixture.
    constexpr auto type = gentest::detail::detail_internal::shared_fixture_type<int>();
    gentest::detail::register_shared_fixture(gentest::detail::SharedFixtureScope::Global, std::string_view{}, kFixtureName, &create_one,
                                             nullptr, nullptr, type);
    gentest::detail::register_shared_fixture(gentest::detail::SharedFixtureScope::Global, std::string_view{}, kFixtureName, &create_two,
                                             nullptr, nullptr, type);

    gentest::detail::register_cases(std::span<const gentest::Case>(kCases));
    return gentest::run_all_tests(argc, argv);
}
