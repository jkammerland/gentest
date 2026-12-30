// Runs a team without generated code, to check a build of the runtime.

#include "gentest/runner.h"
#include "gentest/team.h"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace {

using namespace gentest::asserts;

struct Request {
    int                      number = 0;
    std::vector<std::string> words;
    unsigned                 flags : 3 = 5;
};

// The user's warnings apply to the header. A constant that fits must not cause one.
// NOLINTNEXTLINE(bugprone-easily-swappable-parameters): the conversions are what matters.
void takes_numbers(std::uint16_t port, unsigned char byte, float ratio) {
    EXPECT_EQ(port, 8080);
    EXPECT_EQ(byte, 7);
    EXPECT_EQ(ratio, 2.0F);
}

void asks(gentest::Channel<Request> requests, gentest::Event<std::string> answer) {
    requests.send({.number = 2, .words = {"a", "b"}});
    requests.close();
    EXPECT_EQ(answer.wait(), "abab");
}

void answers(gentest::Channel<Request> requests, gentest::Event<std::string> answer) {
    std::string text;
    while (const auto request = requests.receive()) {
        EXPECT_TRUE(request->flags == 5);
        for (int i = 0; i < request->number; ++i)
            for (const auto &word : request->words)
                text += word;
    }
    answer.set(text);
}

void question(void *) {
    gentest::Team team;
    auto          requests = team.channel<Request>("requests");
    auto          answer   = team.event<std::string>("answer");
    team.add<asks>(requests, answer);
    team.add<answers>(requests, answer);
    team.add<takes_numbers>(8080, 7, 2);
    EXPECT_TRUE(team.run());
}

const gentest::Case cases[] = {{
    .name  = "team/question",
    .fn    = &question,
    .file  = __FILE__,
    .line  = 35,
    .suite = "team",
}};

} // namespace

auto main(int argc, char **argv) -> int {
    std::vector<const char *> arguments(argv, argv + argc);
    return gentest::run_cases(cases, arguments);
}
