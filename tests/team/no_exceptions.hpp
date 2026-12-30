#pragma once

// Built without exceptions: a failed ASSERT, FAIL or skip() ends the process at once.

#include "gentest/context.h"
#include "gentest/team.h"
#include "gentest/test.h"
#include "system.h"

using namespace gentest::asserts;

namespace team {

inline void says_hello(gentest::Event<std::string> greeting) { greeting.set("hello"); }
inline void hears_hello(gentest::Event<std::string> greeting) { ASSERT_EQ(greeting.wait(), "hello"); }
inline void waits_forever(gentest::Event<> never) { never.wait(); }
inline void checks_then_asserts(gentest::Event<> never) {
    EXPECT_EQ(1, 2);
    ASSERT_EQ(3, 4);
    never.set();
}
inline void skips() {
    gentest::skip("not here");
    EXPECT_EQ(5, 6);
}
[[using gentest: test("no_exceptions/passes")]]
inline void passes() {
    gentest::Team team;
    auto          greeting = team.event<std::string>("greeting");
    team.add<says_hello>(greeting);
    team.add<hears_hello>(greeting);
    EXPECT_TRUE(team.run());
}
[[using gentest: test("no_exceptions/asserts")]]
inline void asserts() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<checks_then_asserts>(never);
    team.add<waits_forever>(never);
    team.run();
}
[[using gentest: test("no_exceptions/skip")]]
inline void skip_inside() {
    // Without exceptions, a skip never destroys the locals, and a leak checker would report them.
    static gentest::Team team;
    team.add<skips>();
    team.run();
}
// The library would see what the function left behind, so none of its destructors may run.
inline void skips_with_library() {
    fromLibrary<void()>("TEAM_TEST_LIBRARY", "abortAtExit")();
    gentest::skip("not here");
}
[[using gentest: test("no_exceptions/skip_with_library")]]
inline void skip_with_library() {
    static gentest::Team team;
    team.add<skips_with_library>();
    team.run();
}

} // namespace team
