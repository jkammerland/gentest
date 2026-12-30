#include "gentest/context.h"
#include "gentest/detail/fixture_runtime.h"
#include "gentest/detail/runtime_support.h"
#include "gentest/temporary_directory.h"

#include <source_location>
#include <string>

int main() {
    // Assertions and mocks format the consumer's call site through the shared runtime.
    if (gentest::detail::trim_source_path("project/tests/unit/file.cpp") != "tests/unit/file.cpp") {
        return 1;
    }

    const auto location = std::source_location::current();
    const auto site     = gentest::detail::loc_to_string(location);
    if (!site.ends_with("consumer.cpp:" + std::to_string(location.line()))) {
        return 1;
    }

    const auto prefix = "EXPECT_EQ    failed at " + site;
    if (gentest::detail::failure_text("EXPECT_EQ", location) != prefix ||
        gentest::detail::format_failure_text("EXPECT_EQ", location, "value={}", 42) != prefix + ": value=42") {
        return 1;
    }

    const gentest::TemporaryDirectory directory;

    auto  context                  = gentest::get_current_context();
    auto  guard                    = gentest::set_current_context(context);
    auto *setup_shared_fixtures    = &gentest::detail::setup_shared_fixtures;
    auto *teardown_shared_fixtures = &gentest::detail::teardown_shared_fixtures;
    (void)setup_shared_fixtures;
    (void)teardown_shared_fixtures;
    auto *log_fn                  = &gentest::log;
    auto *skip_fn                 = &gentest::skip;
    auto *xfail_fn                = &gentest::xfail;
    auto *add_log_sink_fn         = &gentest::add_log_sink;
    auto *remove_log_sink_fn      = &gentest::remove_log_sink;
    auto *remove_all_log_sinks_fn = &gentest::remove_all_log_sinks;
    (void)add_log_sink_fn;
    (void)remove_log_sink_fn;
    (void)remove_all_log_sinks_fn;
    gentest::skip_if(false, "unused");
    gentest::xfail_if(false, "unused");
    return log_fn == nullptr || skip_fn == nullptr || xfail_fn == nullptr ? 1 : 0;
}
