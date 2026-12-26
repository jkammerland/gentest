// Regression: gentest's public headers must compile when the language has no
// char8_t type (this TU is built with -fno-char8_t or /Zc:char8_t-).
#include "gentest/async.h"
#include "gentest/bench_util.h"
#include "gentest/benchmark.h"
#include "gentest/detail/generated_runtime.h"
#include "gentest/fixture.h"
#include "gentest/format_value.h"
#include "gentest/framework_events.h"
#include "gentest/log_sink.h"
#include "gentest/matchers.h"
#include "gentest/mock.h"
#include "gentest/notification.h"
#include "gentest/runner.h"
#include "gentest/runner_fmt.h"
#include "gentest/test.h"

#if defined(__cpp_char8_t)
#error "char8_t must be off here"
#endif

#include <string_view>
#include <vector>

namespace {

void utf8_text(void *) { gentest::asserts::EXPECT_EQ(std::string_view(u8"\u00e9"), std::string_view("\xc3\xa9")); }

} // namespace

int main(int argc, char **argv) {
    const gentest::Case cases[]{
        {.name = "no_char8/passing/utf8_text", .fn = utf8_text, .suite = "no_char8"},
    };
    std::vector<const char *> args(argv, argv + argc);
    return gentest::run_cases(cases, args);
}
