#pragma once

// Driven by tests/scripts/test_team.py. The cases in "team/fails" fail on purpose.

#include "gentest/context.h"
#include "gentest/record.h"
#include "gentest/team.h"
#include "gentest/temporary_directory.h"
#include "gentest/test.h"
#include "system.h"
#if !defined(_WIN32)
#include "../../src/team/protocol.h"

#include <sys/ioctl.h>
#include <sys/socket.h>
#endif

#include <algorithm>
#include <array>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <limits>
#include <list>
#include <map>
#include <numeric>
#include <set>
#include <string>
#include <unordered_map>
#include <variant>
#include <vector>

using namespace gentest::asserts;
using namespace std::chrono_literals;

namespace team {

// Values.

enum class Color : std::uint8_t { red, green = 200 };
struct Point {
    int  x                               = 1;
    int  y                               = 2;
    bool operator==(const Point &) const = default;
};
struct Circle {
    double radius                           = 0;
    bool   operator==(const Circle &) const = default;
};
struct Everything {
    std::int64_t                        smallest = std::numeric_limits<std::int64_t>::min();
    std::uint64_t                       largest  = std::numeric_limits<std::uint64_t>::max();
    float                               third    = 1.0F / 3.0F;
    double                              infinite = std::numeric_limits<double>::infinity();
    char                                letter   = 'g';
    bool                                yes      = true;
    Color                               color    = Color::green;
    std::string                         text     = "default"; // The defaults must not stay in a value that arrives.
    std::filesystem::path               path     = "some/file";
    std::vector<int>                    list     = {1, 2, 3};
    std::map<std::string, Point>        map      = {{"a", {3, 4}}};
    std::unordered_map<int, Point>      table    = {{7, {8, 9}}};
    std::set<std::string>               set      = {"x"};
    std::array<Point, 2>                pair     = {};
    std::optional<Point>                maybe    = Point{};
    std::optional<int>                  empty;
    std::variant<Point, Circle>         shape                                = Point{};
    std::tuple<int, std::string>        tuple                                = {5, "five"};
    std::chrono::milliseconds           time                                 = 7ms;
    std::vector<std::byte>              bytes                                = {std::byte{0}, std::byte{255}};
    std::vector<bool>                   bits                                 = {true, false, true};
    std::deque<std::list<std::uint8_t>> nested                               = {{1}, {}};
    std::vector<std::uint8_t>           raw                                  = {0, 255};
    std::unordered_multimap<int, int>   multimap                             = {{1, 2}, {1, 3}};
    bool                                operator==(const Everything &) const = default;
};
inline auto changed() -> Everything {
    Everything value;
    value.text  = std::string("a\0b", 3);
    value.list  = {};
    value.map   = {{"", {}}, {"b", {5, 6}}};
    value.maybe = std::nullopt;
    value.empty = 4;
    value.shape = Circle{.radius = 1.5};
    value.set.clear();
    return value;
}

inline void sends_everything(gentest::Event<Everything> event, gentest::Channel<Everything> channel) {
    event.set(changed());
    channel.send({});
    channel.send(changed());
    channel.close();
}
inline void receives_everything(Everything argument, const Everything &other, gentest::Event<Everything> event,
                                gentest::Channel<Everything> channel) {
    EXPECT_TRUE(argument == Everything{});
    EXPECT_TRUE(other == changed());
    EXPECT_TRUE(event.wait() == changed());
    EXPECT_TRUE(channel.receive() == Everything{});
    EXPECT_TRUE(channel.receive() == changed());
    EXPECT_FALSE(channel.receive().has_value());
    EXPECT_FALSE(channel.receive().has_value()); // It stays at its end.
}
[[using gentest: test("values")]]
inline void values() {
    gentest::Team team;
    auto          event   = team.event<Everything>("event");
    auto          channel = team.channel<Everything>("channel");
    team.add<sends_everything>(event, channel);
    team.add<receives_everything>(Everything{}, changed(), event, channel);
    EXPECT_TRUE(team.run());
}

// Values that contain themselves.
struct Node {
    int               value = 0;
    std::vector<Node> next;
};
inline auto chain(int length) -> Node { return length == 1 ? Node{} : Node{.value = length, .next = {chain(length - 1)}}; }
inline auto lengthOf(const Node &node) -> int { return node.next.empty() ? 1 : 1 + lengthOf(node.next.front()); }

inline void gives_chain(int length, gentest::Event<Node> event) { event.set(chain(length)); }
inline void takes_chain(const Node &argument, gentest::Event<Node> event) {
    EXPECT_EQ(lengthOf(argument), 50);
    EXPECT_EQ(lengthOf(event.wait()), 50);
}
[[using gentest: test("nested_values")]]
inline void nested_values() {
    gentest::Team team;
    auto          event = team.event<Node>("chain");
    team.add<gives_chain>(50, event);
    team.add<takes_chain>(chain(50), event);
    EXPECT_TRUE(team.run());
}
[[using gentest: test("fails/deep_value")]]
inline void deep_value() {
    gentest::Team team;
    team.add<gives_chain>(51, team.event<Node>("chain"));
    team.run();
}
[[using gentest: test("fails/deep_argument")]]
inline void deep_argument() {
    gentest::Team team;
    team.add<takes_chain>(chain(51), team.event<Node>("chain"));
    team.run();
}

// An argument is converted as in a call of the function.
enum Level { low = 1, high = 300 };
struct TextOnce {
    operator std::string() && { return "moved"; }
};
struct TextLater {
    operator std::string() { return "not const"; }
};
inline void takes_converted(const std::string &once, std::string later, int level, double number, int cut_off) {
    EXPECT_EQ(once, "moved");
    EXPECT_EQ(later, "not const");
    EXPECT_EQ(level, 300);
    EXPECT_EQ(number, 3.0);
    EXPECT_EQ(cut_off, -2);
}
[[using gentest: test("converted_arguments")]]
inline void converted_arguments() {
    gentest::Team team;
    TextLater     later;
    team.add<takes_converted>(TextOnce{}, later, high, 3, -2.9);
    EXPECT_TRUE(team.run());
}

inline void echoes(gentest::Channel<std::string> in, gentest::Channel<std::string> out) {
    while (const auto text = in.receive())
        out.send(*text);
    out.close();
}
inline void sends_large_values(gentest::Channel<std::string> out, gentest::Channel<std::string> in) {
    const std::array sizes{std::size_t{0}, std::size_t{65535}, std::size_t{65536}, std::size_t{5} << 20U};
    for (const auto size : sizes)
        out.send(std::string(size, 'x'));
    out.close();
    for (const auto size : sizes)
        EXPECT_EQ(in.receive().value_or("nothing").size(), size);
}
// A byte takes a byte, whatever its value.
inline void sends_bytes(gentest::Event<std::vector<std::uint8_t>> bytes) {
    bytes.set(std::vector<std::uint8_t>(std::size_t{16} << 20U, std::uint8_t{200}));
}
inline void receives_bytes(gentest::Event<std::vector<std::uint8_t>> bytes) {
    const auto got = bytes.wait();
    EXPECT_EQ(got.size(), std::size_t{16} << 20U);
    EXPECT_EQ(got.back(), 200);
}
[[using gentest: test("large_bytes")]]
inline void large_bytes() {
    gentest::Team team;
    auto          bytes = team.event<std::vector<std::uint8_t>>("bytes");
    team.add<sends_bytes>(bytes);
    team.add<receives_bytes>(bytes);
    EXPECT_TRUE(team.run());
}
[[using gentest: test("large_values")]]
inline void large_values() {
    gentest::Team team;
    auto          there = team.channel<std::string>("there");
    auto          back  = team.channel<std::string>("back");
    team.add<echoes>(there, back);
    team.add<sends_large_values>(there, back);
    EXPECT_TRUE(team.run());
}

// Events, channels and barriers.

struct Job {
    int              id = 0;
    std::vector<int> numbers;
};
struct Result {
    int  id  = 0;
    long sum = 0;
};
inline void producer(gentest::Channel<Job> jobs) {
    for (int id = 0; id < 200; ++id)
        jobs.send({.id = id, .numbers = {id, id, 1}});
    jobs.close();
}
inline void worker(int number, gentest::Barrier ready, gentest::Channel<Job> jobs, gentest::Channel<Result> results,
                   gentest::Barrier finished, gentest::Event<> all_done) {
    ready.arrive_and_wait();
    while (const auto job = jobs.receive())
        results.send({.id = job->id, .sum = std::accumulate(job->numbers.begin(), job->numbers.end(), 0L)});
    finished.arrive_and_wait();
    if (number == 0) {
        results.close();
        all_done.set();
    }
    all_done.wait();
}
inline void collector(gentest::Channel<Result> results) {
    std::map<int, long> sums;
    while (const auto result = results.receive())
        sums[result->id] = result->sum;
    ASSERT_EQ(sums.size(), 200U);
    for (const auto &[id, sum] : sums)
        EXPECT_EQ(sum, 2L * id + 1);
}
[[using gentest: test("workers")]]
inline void workers() {
    gentest::Team team;
    auto          jobs     = team.channel<Job>("jobs", 2);
    auto          results  = team.channel<Result>("results", 1);
    auto          ready    = team.barrier("ready");
    auto          finished = team.barrier("finished");
    auto          all_done = team.event("all done");
    team.add<producer>(jobs);
    for (int number = 0; number < 3; ++number)
        team.add<worker>(number, ready, jobs, results, finished, all_done).named("worker " + std::to_string(number));
    team.add<collector>(results);
    EXPECT_TRUE(team.run());
}

inline void takes_turns(int me, gentest::Barrier barrier, gentest::Channel<int> steps) {
    for (int round = 0; round < 50; ++round) {
        if (round % 2 == me)
            steps.send(round);
        barrier.arrive_and_wait();
    }
    if (me == 0)
        steps.close();
}
inline void counts(gentest::Channel<int> steps) {
    for (int round = 0; round < 50; ++round)
        EXPECT_EQ(steps.receive().value_or(-1), round);
}
[[using gentest: test("barrier_again")]]
inline void barrier_again() {
    gentest::Team team;
    auto          barrier = team.barrier("round");
    auto          steps   = team.channel<int>("steps");
    team.add<takes_turns>(0, barrier, steps);
    team.add<takes_turns>(1, barrier, steps);
    team.add<counts>(steps);
    EXPECT_TRUE(team.run());
}

// The one that has waited longest gets the next value, wherever it is in the team.
inline void waits_in_turn(int turn, gentest::Channel<int> numbers) {
    nap(turn * 500);
    EXPECT_EQ(numbers.receive().value_or(-1), turn);
}
inline void sends_in_turn(gentest::Channel<int> numbers) {
    nap(1500);
    numbers.send(0);
    numbers.send(1);
}
[[using gentest: test("served_in_order")]]
inline void served_in_order() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    team.add<waits_in_turn>(1, numbers);
    team.add<waits_in_turn>(0, numbers);
    team.add<sends_in_turn>(numbers);
    EXPECT_TRUE(team.run());
}

// Processes.

inline void does_nothing() {}
[[using gentest: test("several_teams")]]
inline void several_teams() {
    for (int i = 0; i < 8; ++i) {
        gentest::Team team;
        team.add<does_nothing>();
        EXPECT_TRUE(team.run());
    }
}

// What a function starts has neither the private variable nor the channel.
inline void starts_a_shell() {
#if defined(_WIN32)
    EXPECT_EQ(std::system("if defined GENTEST_PRIVATE_TEAM_MODE exit 1"), 0);
#else
    EXPECT_EQ(std::system("test -z \"$GENTEST_PRIVATE_TEAM_MODE\""), 0);
    EXPECT_NE(std::system("(: >&3) 2>/dev/null"), 0);
#endif
}
[[using gentest: test("inherits_nothing")]]
inline void inherits_nothing() {
    gentest::Team team;
    team.add<starts_a_shell>();
    EXPECT_TRUE(team.run());
}

inline void own_process(std::int64_t runner) noexcept {
    EXPECT_NE(processId(), runner);
    EXPECT_NE(parentId(), runner); // The supervisor is in between.
}
template <int Value> void is_a_template(int expected) { EXPECT_EQ(Value, expected); }
[[using gentest: test("processes")]]
inline void processes() {
    gentest::Team team;
    team.add<own_process>(processId());
    team.add<is_a_template<3>>(3);
    team.add<is_a_template<4>>(4);
    EXPECT_TRUE(team.run());
}

inline void journal_writer(const std::filesystem::path &file, gentest::Event<> written) {
    std::ofstream stream(file, std::ios::binary);
    stream << "saved" << std::flush << "lost"; // The end stays in the buffer.
    written.set();
    gentest::crash();
}
inline void journal_reader(const std::filesystem::path &file, gentest::Event<> written) {
    written.wait();
    EXPECT_EQ(std::filesystem::file_size(file), 5U);
}
[[using gentest: test("crash")]]
inline void crash(gentest::TemporaryDirectory &directory) {
    gentest::Team team;
    auto          written = team.event("written");
    const auto    file    = directory.path() / "journal";
    team.add<journal_writer>(file, written).expect_crash();
    team.add<journal_reader>(file, written);
    EXPECT_TRUE(team.run());
}

inline void sends_two(gentest::Channel<int> channel) {
    channel.send(1);
    channel.send(2);
}
inline void crashes_after_one(gentest::Channel<int> channel) {
    EXPECT_EQ(channel.receive().value_or(0), 1);
    gentest::crash();
}
[[using gentest: test("receiver_crashes")]]
inline void receiver_crashes() {
    gentest::Team team;
    auto          channel = team.channel<int>("channel");
    team.add<sends_two>(channel);
    team.add<crashes_after_one>(channel).expect_crash();
    EXPECT_TRUE(team.run());
}

inline void waits_for_value(gentest::Event<int> value, int expected) { EXPECT_EQ(value.wait(), expected); }
inline void sets_after(gentest::Event<int> value, int ms, int number) {
    nap(ms);
    value.set(number);
}
inline auto async_team(int number) -> gentest::awaitable<bool> {
    gentest::Team team;
    auto          value = team.event<int>("value");
    team.add<sets_after>(value, 100, number);
    team.add<waits_for_value>(value, number);
    co_return co_await team.run_async();
}
[[using gentest: test("async/one")]]
inline auto async_one() -> gentest::awaitable<> {
    EXPECT_TRUE(co_await async_team(1));
}
[[using gentest: test("async/two")]]
inline auto async_two() -> gentest::awaitable<> {
    EXPECT_TRUE(co_await async_team(2));
}
[[using gentest: test("async/fails")]]
inline auto async_fails() -> gentest::awaitable<> {
    gentest::Team team;
    auto          value = team.event<int>("value");
    team.add<sets_after>(value, 0, 1);
    team.add<waits_for_value>(value, 2);
    EXPECT_FALSE(co_await team.run_async());
}
inline void hangs() { nap(3600 * 1000); }
inline void fails_then_hangs() {
    EXPECT_EQ(1, 2);
    hangs();
}
inline auto hanging_team() -> gentest::awaitable<> {
    gentest::Team team;
    team.add<fails_then_hangs>();
    (void)co_await team.run_async();
}
// What the team found before the deadline is reported too.
[[using gentest: test("async/deadline")]]
inline auto async_deadline() -> gentest::awaitable<> {
    const auto result = co_await gentest::async::wait_for(hanging_team(), 3000ms);
    EXPECT_TRUE(result.timed_out());
}

inline void prints_and_logs() {
    std::puts("printed by a function");
    gentest::log("logged by a function");
    EXPECT_EQ(1, 2);
}
[[using gentest: test("fails/logs")]]
inline void logs() {
    std::puts("printed by the test");
    gentest::Team team;
    team.add<prints_and_logs>();
    team.run();
}

// The end of a process that failed must not cost what it printed.
inline void prints_and_asserts() {
    std::printf("held by printf\n");
    std::cout << "held by cout\n";
    ASSERT_EQ(1, 2);
}
[[using gentest: test("fails/output_before_assert")]]
inline void output_before_assert() {
    gentest::Team team;
    team.add<prints_and_asserts>();
    team.run();
}

// Neither may it cost what the function wrote to a file of its own.
inline void writes_and_asserts(const std::filesystem::path &file) {
    static std::FILE *trace = nullptr;
    trace                   = std::fopen(file.string().c_str(), "w");
    ASSERT_TRUE(trace != nullptr);
    (void)std::fputs("the last step", trace);
    ASSERT_EQ(1, 2);
}
[[using gentest: test("fails/file_before_assert")]]
inline void file_before_assert(gentest::TemporaryDirectory &directory) {
    const auto    file = directory.path() / "trace";
    gentest::Team team;
    team.add<writes_and_asserts>(file);
    team.run();
    EXPECT_EQ(std::filesystem::file_size(file), 13U);
}

// Rules 1, 4 and 5: each way to fail is reported, with its cause and not its consequences.

inline void waits_forever(gentest::Event<> never) { never.wait(); }
inline void check_fails() { EXPECT_EQ(1 + 1, 3, "with a message"); }
inline void assert_fails(gentest::Event<> never) {
    ASSERT_EQ(1 + 1, 3);
    never.set();
}
inline void throws() { throw std::runtime_error("thrown by a function"); }
inline void throws_assertion() { throw gentest::assertion("nobody recorded this"); }
inline void aborts() { std::abort(); }
inline void exits() { std::exit(0); }
inline void exits_with_code() { std::_Exit(7); }
inline void exits_with_negative_code() { std::exit(-1); }
inline void library_aborts_at_exit() { fromLibrary<void()>("TEAM_TEST_LIBRARY", "abortAtExit")(); }
inline void event_at_exit(gentest::Event<> late) {
    static auto kept = late;
    std::atexit([] { kept.set(); });
}
inline void fails_and_dies() {
    EXPECT_EQ(1, 2);
    killProcess(processId());
}
inline void fails_at_exit() {
    std::atexit([] { EXPECT_EQ(10, 20); });
}
inline void hangs_at_exit() {
    std::atexit([] { hangs(); });
}
inline void changes_exit_status() {
    std::atexit([] { std::_Exit(23); });
}
template <auto Function> void run_one(std::chrono::milliseconds timeout = 30000ms) {
    gentest::Team team({.timeout = timeout});
    team.add<Function>();
    team.run();
}
[[using gentest: test("fails/check")]] inline void           run_check_fails() { run_one<check_fails>(); }
[[using gentest: test("fails/exception")]] inline void       run_throws() { run_one<throws>(); }
[[using gentest: test("fails/assertion")]] inline void       run_throws_assertion() { run_one<throws_assertion>(); }
[[using gentest: test("fails/abort")]] inline void           run_aborts() { run_one<aborts>(); }
[[using gentest: test("fails/exit")]] inline void            run_exits() { run_one<exits>(); }
[[using gentest: test("fails/exit_code")]] inline void       run_exits_with_code() { run_one<exits_with_code>(); }
[[using gentest: test("fails/negative_code")]] inline void   run_exits_with_negative_code() { run_one<exits_with_negative_code>(); }
[[using gentest: test("fails/library_at_exit")]] inline void run_library_aborts_at_exit() { run_one<library_aborts_at_exit>(); }
[[using gentest: test("fails/event_at_exit")]]
inline void run_event_at_exit() {
    gentest::Team team;
    team.add<event_at_exit>(team.event("late"));
    team.run();
}
[[using gentest: test("fails/check_then_death")]] inline void run_fails_and_dies() { run_one<fails_and_dies>(); }
[[using gentest: test("fails/at_exit")]] inline void          run_fails_at_exit() { run_one<fails_at_exit>(); }
[[using gentest: test("fails/hang_at_exit")]] inline void     run_hangs_at_exit() { run_one<hangs_at_exit>(5000ms); }
[[using gentest: test("fails/status_at_exit")]] inline void   run_changes_exit_status() { run_one<changes_exit_status>(); }
[[using gentest: test("fails/unexpected_crash")]] inline void run_crash() { run_one<gentest::crash>(); }
[[using gentest: test("fails/hang")]] inline void             run_hangs() { run_one<hangs>(5000ms); }

[[using gentest: test("fails/assert")]]
inline void assert_stops_everyone() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<assert_fails>(never);
    team.add<waits_forever>(never);
    team.run();
}
inline void fails_first(gentest::Event<> failed) {
    EXPECT_EQ(1, 2);
    failed.set();
}
inline void fails_second(gentest::Event<> failed) {
    failed.wait();
    ASSERT_EQ(3, 4);
}
[[using gentest: test("fails/independent")]]
inline void independent_failures() {
    gentest::Team team;
    auto          failed = team.event("failed");
    team.add<fails_first>(failed);
    team.add<fails_second>(failed);
    team.run();
}
inline void fails_often() {
    for (int i = 0; i < 5000; ++i)
        EXPECT_EQ(i, -1);
}
[[using gentest: test("fails/often")]] inline void run_fails_often() { run_one<fails_often>(); }

inline void dies_while_others_wait(gentest::Event<std::int64_t> victim) { killProcess(victim.wait()); }
inline void gives_its_id(gentest::Event<std::int64_t> victim, gentest::Event<> never) {
    victim.set(processId());
    never.wait();
}
inline void could_help(gentest::Event<> never) {
    (void)never;
    hangs();
}
[[using gentest: test("fails/killed_while_waiting")]]
inline void killed_while_waiting() {
    gentest::Team team;
    auto          victim = team.event<std::int64_t>("victim");
    auto          never  = team.event("never");
    team.add<gives_its_id>(victim, never);
    team.add<dies_while_others_wait>(victim);
    team.add<could_help>(never);
    team.run();
}

// Rule 2: mistakes in the test are errors before anything starts.

inline void touches(gentest::Event<> event) { event.set(); }
inline void nothing() { say("started", processId()); }
[[using gentest: test("fails/never_run")]]
inline void never_run() {
    gentest::Team team;
    team.add<nothing>();
}
// The first failure is enough.
[[using gentest: test("fails/failed_before_run")]]
inline void failed_before_run() {
    gentest::Team team;
    team.add<nothing>();
    EXPECT_EQ(1, 2);
}
[[using gentest: test("fails/thrown_before_run")]]
inline void thrown_before_run() {
    gentest::Team team;
    team.add<nothing>();
    throw std::runtime_error("thrown by the test");
}
inline void takes_text(int number, const std::string &text) { EXPECT_EQ(text.size(), static_cast<std::size_t>(number)); }
[[using gentest: test("fails/large_arguments")]]
inline void large_arguments() {
    gentest::Team team;
    team.add<takes_text>(1, std::string(std::size_t{17} << 20U, 'x'));
    team.run();
}
inline void takes_numbers(int count, std::uint16_t port, unsigned size, std::uint8_t level, int large, std::int64_t none) {
    EXPECT_EQ(count, port);
    EXPECT_EQ(size, level);
    EXPECT_EQ(large, none);
}
[[using gentest: test("fails/arguments_out_of_range")]]
inline void arguments_out_of_range() {
    gentest::Team team;
    team.add<takes_numbers>(1, 70000, -1, high, 2147483648.0, std::numeric_limits<double>::quiet_NaN());
    team.run();
}
[[using gentest: test("fails/empty")]]
inline void empty_team() {
    gentest::Team team;
    team.run();
}
[[using gentest: test("fails/run_twice")]]
inline void run_twice() {
    gentest::Team team;
    team.add<touches>(team.event("event"));
    EXPECT_TRUE(team.run());
    EXPECT_FALSE(team.run());
}
[[using gentest: test("fails/mistakes")]]
inline void mistakes() {
    gentest::Team other;
    gentest::Team team({.timeout = 0ms});
    team.add<touches>(other.event("theirs"));
    team.add<nothing>().named("twin");
    team.add<nothing>().named("twin");
    team.add<nothing>().named("two\nlines");
    (void)team.event("same");
    (void)team.barrier("same");
    (void)team.event("");
    (void)team.channel<int>("no room", 0);
    EXPECT_FALSE(team.run());
    EXPECT_FALSE(other.run());
}
[[using gentest: test("fails/added_late")]]
inline void added_late() {
    gentest::Team team;
    team.add<touches>(team.event("event"));
    EXPECT_TRUE(team.run());
    team.add<nothing>();
}
inline void                                         nested() { run_one<nothing>(); }
[[using gentest: test("fails/nested")]] inline void run_nested() { run_one<nested>(); }
[[using gentest: test("fails/used_by_test")]]
inline void used_by_test() {
    gentest::Team team;
    auto          event = team.event("event");
    team.add<touches>(event);
    EXPECT_TRUE(team.run());
    event.wait();
}

// Rule 3: a wait that can't end fails at once.

inline void returns_early(gentest::Event<> never) { (void)never; }
[[using gentest: test("fails/nobody_sets")]]
inline void nobody_sets() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<waits_forever>(never);
    team.add<returns_early>(never);
    team.add<hangs>(); // It can't help: it was not given the event.
    team.run();
}
inline void returns_slowly(gentest::Event<> never) {
    (void)never;
    std::atexit([] { hangs(); });
}
[[using gentest: test("fails/returned_cannot_help")]]
inline void returned_cannot_help() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<waits_forever>(never);
    team.add<returns_slowly>(never);
    team.run();
}
inline void crashes_early(gentest::Event<> never) {
    gentest::crash();
    never.set();
}
[[using gentest: test("fails/crash_before_set")]]
inline void crash_before_set() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<crashes_early>(never).expect_crash();
    team.add<waits_forever>(never);
    team.run();
}
inline void waits_then_sets(gentest::Event<> first, gentest::Event<> second) {
    first.wait();
    second.set();
}
[[using gentest: test("fails/deadlock")]]
inline void deadlock() {
    gentest::Team team;
    auto          left  = team.event("left");
    auto          right = team.event("right");
    team.add<waits_then_sets>(left, right).named("one");
    team.add<waits_then_sets>(right, left).named("two");
    team.run();
}
inline void receives(gentest::Channel<int> channel) { (void)channel.receive(); }
inline void sends(gentest::Channel<int> channel, int count) {
    for (int i = 0; i < count; ++i)
        channel.send(i);
}
[[using gentest: test("fails/never_closed")]]
inline void never_closed() {
    gentest::Team team;
    auto          channel = team.channel<int>("numbers");
    team.add<sends>(channel, 0);
    team.add<receives>(channel);
    team.run();
}
[[using gentest: test("fails/channel_stays_full")]]
inline void channel_stays_full() {
    gentest::Team team;
    auto          channel = team.channel<int>("numbers", 1);
    team.add<sends>(channel, 3);
    team.add<receives>(channel);
    team.run();
}
inline void arrives(gentest::Barrier barrier, int times) {
    for (int i = 0; i < times; ++i)
        barrier.arrive_and_wait();
}
[[using gentest: test("fails/barrier_incomplete")]]
inline void barrier_incomplete() {
    gentest::Team team;
    auto          barrier = team.barrier("start");
    team.add<arrives>(barrier, 2).named("eager");
    team.add<arrives>(barrier, 1).named("lazy");
    team.run();
}

// Rule 6: an expected crash must come true.

[[using gentest: test("fails/no_crash")]]
inline void no_crash() {
    gentest::Team team;
    team.add<nothing>().expect_crash();
    team.run();
}
[[using gentest: test("fails/wrong_crash")]]
inline void wrong_crash() {
    gentest::Team team;
    team.add<aborts>().expect_crash();
    team.run();
}
inline void dies_alone() { killProcess(processId()); }
[[using gentest: test("fails/other_kill")]]
inline void other_kill() {
    gentest::Team team;
    team.add<dies_alone>().expect_crash();
    team.run();
}
inline void crashes_at_exit() {
    std::atexit([] { gentest::crash(); });
}
[[using gentest: test("fails/crash_at_exit")]]
inline void crash_at_exit() {
    gentest::Team team;
    team.add<crashes_at_exit>().expect_crash();
    team.run();
}
inline void fails_then_crashes() {
    EXPECT_EQ(1, 2);
    gentest::crash();
}
[[using gentest: test("fails/check_then_crash")]]
inline void check_then_crash() {
    gentest::Team team;
    team.add<fails_then_crashes>().expect_crash();
    team.run();
}

// Rules 7 and 8: xfail() and skip().

template <auto Function> void run_xfail() {
    gentest::xfail("known");
    run_one<Function>(5000ms);
}
[[using gentest: test("xfail/check")]] inline void       xfail_check() { run_xfail<check_fails>(); }
[[using gentest: test("xfail/exception")]] inline void   xfail_exception() { run_xfail<throws>(); }
[[using gentest: bench("measured/bench")]] inline void   xfail_bench() { run_xfail<fails_and_dies>(); }
[[using gentest: jitter("measured/jitter")]] inline void xfail_jitter() { run_xfail<fails_and_dies>(); }
[[using gentest: bench("measured/mistakes")]]
inline void measured_mistakes() {
    gentest::Team team({.timeout = 0ms});
    team.run();
}
[[using gentest: test("fails/xfail_crash")]] inline void xfail_crash() { run_xfail<fails_then_crashes>(); }
[[using gentest: test("fails/xfail_hang")]] inline void  xfail_hang() { run_xfail<hangs>(); }
[[using gentest: test("fails/xfail_never_run")]]
inline void xfail_never_run() {
    gentest::xfail("known");
    gentest::Team team;
}
inline void                                                calls_xfail() { gentest::xfail("inside"); }
[[using gentest: test("fails/xfail_inside")]] inline void  xfail_inside() { run_one<calls_xfail>(); }
inline void                                                records() { gentest::record_property("key", 1); }
[[using gentest: test("fails/record_inside")]] inline void record_inside() { run_one<records>(); }

inline void skips(gentest::Event<> never) {
    if (processId() != 0)
        gentest::skip("not on this machine");
    never.set();
}
[[using gentest: test("skip/alone")]]
inline void skip_alone() {
    gentest::Team team;
    team.add<skips>(team.event("never"));
    team.run();
}
[[using gentest: test("skip/others_wait")]]
inline void skip_others_wait() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<skips>(never);
    team.add<waits_forever>(never);
    team.run();
}
[[using gentest: test("fails/skip_and_failure")]]
inline void skip_and_failure() {
    gentest::Team team;
    team.add<skips>(team.event("never"));
    team.add<check_fails>();
    team.run();
}
// Others wait for the one that skips, but these don't, and still run.
inline void fails_late() {
    nap(300);
    EXPECT_EQ(1, 2);
}
inline void exits_badly_late() {
    std::atexit([] {
        nap(300);
        std::_Exit(23);
    });
}
template <auto Function> void run_beside_skip() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<skips>(never);
    team.add<waits_forever>(never);
    team.add<Function>();
    team.run();
}
[[using gentest: test("fails/skip_and_late_check")]] inline void skip_and_late_check() { run_beside_skip<fails_late>(); }
[[using gentest: test("fails/skip_and_late_exit")]] inline void  skip_and_late_exit() { run_beside_skip<exits_badly_late>(); }
[[using gentest: test("skip/others_finish")]] inline void        skip_others_finish() { run_beside_skip<does_nothing>(); }

[[using gentest: test("fails/skip_and_two_waits")]]
inline void skip_and_two_waits() {
    gentest::Team team;
    auto          skipped = team.event("skipped");
    team.add<skips>(skipped);
    team.add<waits_forever>(skipped).named("excused");
    team.add<waits_forever>(team.event("never")).named("blamed");
    team.run();
}
[[using gentest: test("fails/skip_and_deadlock")]]
inline void skip_and_deadlock() {
    gentest::Team team;
    auto          never = team.event("never");
    team.add<skips>(team.event("other"));
    team.add<waits_forever>(never);
    team.run();
}

inline void sends_one(gentest::Channel<int> channel) { channel.send(1); }
inline void ignores(gentest::Channel<int> channel) { (void)channel; }
inline void skips_with(gentest::Channel<int> channel, gentest::Event<> event) {
    ignores(channel);
    (void)event;
    gentest::skip("not on this machine");
}
inline void sends_then_skips(gentest::Channel<int> channel) {
    channel.send(1);
    gentest::skip("not on this machine");
}
inline void waits_then_receives(gentest::Channel<int> channel, gentest::Event<> event) {
    event.wait();
    (void)channel.receive();
}
// What another process skipped doesn't explain a value that nobody received.
[[using gentest: test("fails/skip_and_unread")]]
inline void skip_and_unread() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    team.add<skips>(team.event("event"));
    team.add<sends_one>(numbers);
    team.add<ignores>(numbers);
    team.run();
}
[[using gentest: test("fails/skip_and_wait_and_unread")]]
inline void skip_and_wait_and_unread() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    auto          other   = team.channel<int>("other");
    auto          never   = team.event("never");
    team.add<skips_with>(other, never);
    team.add<waits_forever>(never);
    team.add<sends_one>(numbers);
    team.add<ignores>(numbers);
    team.run();
}
[[using gentest: test("fails/sender_skips")]]
inline void sender_skips() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    team.add<sends_then_skips>(numbers);
    team.add<ignores>(numbers);
    team.run();
}
inline void sends_then_waits(gentest::Channel<int> channel, gentest::Event<> event) {
    channel.send(1);
    event.wait();
}
[[using gentest: test("fails/sender_waits")]]
inline void sender_waits() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    auto          other   = team.channel<int>("other");
    auto          event   = team.event("event");
    team.add<skips_with>(other, event);
    team.add<sends_then_waits>(numbers, event);
    team.add<ignores>(numbers);
    team.run();
}
// Here it does.
[[using gentest: test("skip/receiver")]]
inline void receiver_skips() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    team.add<skips_with>(numbers, team.event("event"));
    team.add<sends_one>(numbers);
    team.run();
}
[[using gentest: test("skip/receiver_waits")]]
inline void receiver_waits() {
    gentest::Team team;
    auto          numbers = team.channel<int>("numbers");
    auto          other   = team.channel<int>("other");
    auto          event   = team.event("event");
    team.add<skips_with>(other, event);
    team.add<sends_one>(numbers);
    team.add<waits_then_receives>(numbers, event);
    team.run();
}
inline void adds_work(gentest::Channel<int> jobs, gentest::Event<> event) {
    jobs.send(jobs.receive().value_or(0) + 1);
    event.wait();
    (void)jobs.receive();
}
[[using gentest: test("skip/worker_waits")]]
inline void worker_waits() {
    gentest::Team team;
    auto          jobs  = team.channel<int>("jobs");
    auto          other = team.channel<int>("other");
    auto          event = team.event("event");
    team.add<skips_with>(other, event);
    team.add<sends_one>(jobs);
    team.add<adds_work>(jobs, event);
    team.run();
}

// Rule 9: misuse.

inline void sets_twice(gentest::Event<int> event) {
    event.set(1);
    event.set(2);
}
[[using gentest: test("fails/set_twice")]]
inline void set_twice() {
    gentest::Team team;
    team.add<sets_twice>(team.event<int>("once"));
    team.run();
}
inline void sends_after_close(gentest::Channel<int> channel) {
    channel.close();
    channel.close(); // Harmless.
    channel.send(1);
}
[[using gentest: test("fails/send_after_close")]]
inline void send_after_close() {
    gentest::Team team;
    team.add<sends_after_close>(team.channel<int>("closed"));
    team.run();
}
[[using gentest: test("fails/unread")]]
inline void unread() {
    gentest::Team team;
    team.add<sends>(team.channel<int>("numbers"), 3);
    team.run();
}
inline void sends_then_crashes(gentest::Channel<int> channel) {
    channel.send(1);
    gentest::crash();
}
[[using gentest: test("fails/unread_after_crash")]]
inline void unread_after_crash() {
    gentest::Team team;
    team.add<sends_then_crashes>(team.channel<int>("numbers")).expect_crash();
    team.run();
}
inline void sends_too_much(gentest::Channel<std::string> channel) { channel.send(std::string(std::size_t{17} << 20U, 'x')); }
[[using gentest: test("fails/too_large")]]
inline void too_large() {
    gentest::Team team;
    team.add<sends_too_much>(team.channel<std::string>("large"));
    team.run();
}

// Its order depends on the process, so a value changes on its way.
struct ByWidth {
    static inline int width = 10;
    bool              operator()(int a, int b) const { return a / width < b / width; }
};
using Keys = std::set<int, ByWidth>;
inline void sends_keys(gentest::Channel<Keys> keys) {
    ByWidth::width = 1;
    keys.send(Keys{11, 12});
    keys.close();
}
inline void receives_keys(gentest::Channel<Keys> keys) {
    while (const auto received = keys.receive())
        EXPECT_EQ(received->size(), 2U);
}
[[using gentest: test("fails/changed_value")]]
inline void changed_value() {
    gentest::Team team;
    auto          keys = team.channel<Keys>("keys");
    team.add<sends_keys>(keys);
    team.add<receives_keys>(keys);
    team.run();
}

// Rule 10: other threads.

inline void waits_on_thread(gentest::Event<> event) {
    std::thread([event] { event.wait(); }).join();
}
[[using gentest: test("fails/other_thread")]]
inline void other_thread() {
    gentest::Team team;
    auto          event = team.event("event");
    team.add<waits_on_thread>(event);
    team.add<touches>(event);
    team.run();
}

// Many processes, and much to say.

inline void meets_everyone(int number, gentest::Barrier everyone, gentest::Channel<int> numbers) {
    everyone.arrive_and_wait();
    numbers.send(number);
    everyone.arrive_and_wait();
}
inline void sums_up(gentest::Barrier everyone, gentest::Channel<int> numbers, int count) {
    everyone.arrive_and_wait();
    int sum = 0;
    for (int i = 0; i < count; ++i)
        sum += numbers.receive().value_or(-1000);
    EXPECT_EQ(sum, count * (count - 1) / 2);
    everyone.arrive_and_wait();
}
[[using gentest: test("many")]]
inline void many() {
    gentest::Team team;
    auto          everyone = team.barrier("everyone");
    auto          numbers  = team.channel<int>("numbers", 3);
    for (int number = 0; number < 40; ++number)
        team.add<meets_everyone>(number, everyone, numbers);
    team.add<sums_up>(everyone, numbers, 40);
    EXPECT_TRUE(team.run());
}
inline void                                            says_much() { EXPECT_TRUE(false, std::string(std::size_t{1} << 20U, 'x')); }
[[using gentest: test("fails/much_text")]] inline void much_text() { run_one<says_much>(); }

// Processes that end or freeze where nobody expects it.

// main() breaks one of its processes.
[[using gentest: test("faults")]] inline void faults() {
    gentest::Team team({.timeout = 5000ms});
    team.add<nothing>();
    team.add<nothing>();
    team.run();
}

inline void kills_supervisor() {
    say("member", processId());
    killProcess(parentId());
    hangs();
}
[[using gentest: test("fails/supervisor_killed")]] inline void supervisor_killed() { run_one<kills_supervisor>(); }
inline void                                                    freezes_supervisor() {
    say("supervisor", parentId());
    say("member", processId());
    const auto supervisor = parentId();
    freezeProcess(supervisor);
    // The test run ends both long before this. If it was interrupted, nobody else would.
    nap(20000);
    killProcess(supervisor);
}
[[using gentest: test("fails/supervisor_frozen")]] inline void supervisor_frozen() { run_one<freezes_supervisor>(5000ms); }

inline void does_to_runner(std::int64_t runner, bool freeze) {
    say("supervisor", parentId());
    say("member", processId());
    freeze ? freezeProcess(runner) : killProcess(runner);
    hangs();
}
[[using gentest: test("runner/killed")]]
inline void runner_killed() {
    gentest::Team team;
    team.add<does_to_runner>(processId(), false);
    team.run();
}
// The supervisor keeps the deadline alone.
[[using gentest: test("runner/frozen")]]
inline void runner_frozen() {
    gentest::Team team({.timeout = 5000ms});
    team.add<does_to_runner>(processId(), true);
    team.run();
}

// The program's file is another one by the time that the team starts.
[[using gentest: test("runner/replaced")]]
inline void program_replaced() {
    const auto program = std::filesystem::path(environment("TEAM_TEST_PROGRAM"));
    std::filesystem::rename(program, program.string() + ".old");
    std::filesystem::copy_file(environment("TEAM_TEST_OTHER_PROGRAM"), program);
    run_one<nothing>();
}

#if !defined(_WIN32)
// Another program holds the function's channel and its output, and outlives it.
inline void leaves_a_program() {
    if (const auto program = ::fork(); program == 0) {
        hangs();
    } else {
        say("program", program);
    }
    std::_Exit(5);
}
[[using gentest: test("fails/leftover_program")]] inline void leftover_program() { run_one<leaves_a_program>(); }
inline void                                                   also_starts_a_program(std::int64_t runner) {
    if (const auto program = ::fork(); program == 0)
        hangs();
    else
        say("program", program);
    does_to_runner(runner, false);
}
[[using gentest: test("runner/killed_with_program")]]
inline void runner_killed_with_program() {
    gentest::Team team;
    team.add<also_starts_a_program>(processId());
    team.run();
}

// A copy made with fork() speaks for itself alone. How it ended is up to the process that made it.
template <class F> auto signalOfCopy(F &&run) -> int {
    const auto copy = ::fork();
    if (copy == 0) {
        run();
        std::_Exit(99);
    }
    int status = 0;
    ::waitpid(copy, &status, 0);
    return WIFSIGNALED(status) ? WTERMSIG(status) : 0;
}
inline void makes_copies(gentest::Event<> event) {
    EXPECT_EQ(signalOfCopy([] { gentest::crash(); }), SIGKILL);
    EXPECT_EQ(signalOfCopy([event] { event.set(); }), SIGABRT);
    event.set();
}
[[using gentest: test("fork/copies")]]
inline void fork_copies() {
    gentest::Team team;
    auto          event = team.event("event");
    team.add<makes_copies>(event);
    team.add<waits_forever>(event);
    EXPECT_TRUE(team.run());
}
// These copies leave through the function itself.
inline void copy_returns() {
    if (const auto copy = ::fork(); copy != 0) {
        int status = 0;
        ::waitpid(copy, &status, 0);
        std::_Exit(WEXITSTATUS(status));
    }
}
template <bool Fatal> void copy_fails() {
    const auto copy = ::fork();
    if (copy == 0) {
        if (Fatal)
            ASSERT_EQ(1, 2);
        EXPECT_EQ(1, 2);
        return;
    }
    int status = 0;
    ::waitpid(copy, &status, 0);
    EXPECT_EQ(WEXITSTATUS(status), 1);
}
[[using gentest: test("fails/copy_returns")]] inline void copy_returned() { run_one<copy_returns>(); }
[[using gentest: test("fork/copy_asserts")]] inline void  copy_asserted() { run_one<copy_fails<true>>(); }
[[using gentest: test("fork/copy_expects")]] inline void  copy_expected() { run_one<copy_fails<false>>(); }

// Consequences of the end of a process that others are connected to.
inline auto opened(const std::filesystem::path &pipe, int flags) -> int {
    const int descriptor = ::open(pipe.c_str(), flags);
    ASSERT_GE(descriptor, 0);
    return descriptor;
}
inline void reads_pipe(const std::filesystem::path &pipe, gentest::Barrier connected) {
    const int descriptor = opened(pipe, O_RDONLY);
    connected.arrive_and_wait();
    char byte = 0;
    ASSERT_EQ(::read(descriptor, &byte, 1), 1);
}
inline void holds_pipe(const std::filesystem::path &pipe, gentest::Barrier connected) {
    (void)opened(pipe, O_WRONLY);
    connected.arrive_and_wait();
    hangs();
}
inline void asserts_when_connected(gentest::Barrier connected) {
    connected.arrive_and_wait();
    ASSERT_EQ(1, 2);
}
[[using gentest: test("fails/stopped_together")]]
inline void stopped_together(gentest::TemporaryDirectory &directory) {
    const auto pipe = directory.path() / "pipe";
    ASSERT_EQ(::mkfifo(pipe.c_str(), 0600), 0);
    gentest::Team team;
    auto          connected = team.barrier("connected");
    team.add<holds_pipe>(pipe, connected);
    for (int i = 0; i < 30; ++i)
        team.add<reads_pipe>(pipe, connected);
    team.add<asserts_when_connected>(connected);
    team.run();
}
// The process that failed must not end before the others: they would fail because of that. The supervisor is frozen for a
// moment, so there is time for it.
inline void fails_with_pipe(const std::filesystem::path &pipe, gentest::Barrier connected) {
    (void)opened(pipe, O_WRONLY);
    connected.arrive_and_wait();
    nap(100);
    freezeProcess(parentId());
    ASSERT_EQ(1, 2);
}
inline void exits_at_end_of_pipe(const std::filesystem::path &pipe, gentest::Barrier connected) {
    const int descriptor = opened(pipe, O_RDONLY);
    connected.arrive_and_wait();
    char byte = 0;
    (void)!::read(descriptor, &byte, 1);
    std::_Exit(23);
}
inline void resumes_supervisor(gentest::Barrier connected) {
    connected.arrive_and_wait();
    for (;;) {
        nap(1000);
        ::kill(static_cast<pid_t>(parentId()), SIGCONT);
    }
}
inline void fails_with_connections(const std::filesystem::path &directory) {
    const auto pipe = directory / "pipe";
    ASSERT_EQ(::mkfifo(pipe.c_str(), 0600), 0);
    gentest::Team team;
    auto          connected = team.barrier("connected");
    team.add<fails_with_pipe>(pipe, connected);
    team.add<exits_at_end_of_pipe>(pipe, connected);
    team.add<resumes_supervisor>(connected);
    team.run();
}
[[using gentest: test("fails/connected")]] inline void connected_fails(gentest::TemporaryDirectory &directory) {
    fails_with_connections(directory.path());
}
[[using gentest: test("xfail/connected")]] inline void connected_xfails(gentest::TemporaryDirectory &directory) {
    gentest::xfail("known");
    fails_with_connections(directory.path());
}

// A process that doesn't read what it waited for can't hold up the deadline.
inline void waits_for_text(const std::filesystem::path &pipe, gentest::Event<std::string> text) {
    // Submit the same request as text.wait(), but leave every byte of the reply in the socket.
    namespace protocol = gentest::detail::team;
    const auto request = protocol::frame(protocol::Message{.op = protocol::Op::wait, .object = protocol::HandleAccess::get(text).id});
    ASSERT_EQ(::write(3, request.data(), request.size()), static_cast<ssize_t>(request.size()));

    // Once the supervisor has served the sender too, only part of our reply should fit.
    const int   descriptor = opened(pipe, O_RDONLY);
    std::size_t size       = 0;
    ASSERT_EQ(::read(descriptor, &size, sizeof(size)), static_cast<ssize_t>(sizeof(size)));
    ASSERT_EQ(::close(descriptor), 0);

    int pending = 0;
    ASSERT_EQ(::ioctl(3, FIONREAD, &pending), 0);
    ASSERT_GT(pending, 0);
    ASSERT_LT(static_cast<std::size_t>(pending), size);

    say("frozen", processId());
    freezeProcess(processId());
}
inline void sends_to_frozen(const std::filesystem::path &pipe, gentest::Event<std::string> text) {
    // The reader opens the pipe only after requesting the text.
    const int descriptor = opened(pipe, O_WRONLY);

    // Exceed the default socket buffer even with rounding, up to the team's value limit.
    int       capacity = 0;
    socklen_t length   = sizeof(capacity);
    ASSERT_EQ(::getsockopt(3, SOL_SOCKET, SO_SNDBUF, &capacity, &length), 0);
    ASSERT_GT(capacity, 0);
    const auto        size = std::min(2 * static_cast<std::size_t>(capacity), std::size_t{16} << 20U);
    const std::string value(size, 'x');
    text.set(value);
    EXPECT_EQ(text.wait(), value);

    ASSERT_EQ(::write(descriptor, &size, sizeof(size)), static_cast<ssize_t>(sizeof(size)));
    ASSERT_EQ(::close(descriptor), 0);
}
[[using gentest: test("fails/frozen_receiver")]]
inline void frozen_receiver(gentest::TemporaryDirectory &directory) {
    const auto pipe = directory.path() / "pipe";
    ASSERT_EQ(::mkfifo(pipe.c_str(), 0600), 0);

    gentest::Team team({.timeout = 5000ms});
    auto          text = team.event<std::string>("text");
    team.add<waits_for_text>(pipe, text);
    team.add<sends_to_frozen>(pipe, text);
    team.run();
}

// A thread that reads can hold a stream for ever.
inline void asserts_while_reading() {
    std::array<int, 2> ends{};
    ASSERT_EQ(::pipe(ends.data()), 0);
    std::thread([stream = ::fdopen(ends[0], "r")] { (void)std::fgetc(stream); }).detach();
    nap(100);
    ASSERT_EQ(1, 2);
}
[[using gentest: test("fails/stream_in_use")]] inline void stream_in_use() { run_one<asserts_while_reading>(5000ms); }

// Only a crash that came true was expected.
inline void exits_as_if_crashed() {
    const auto message = gentest::detail::team::frame(gentest::detail::team::Message{.op = gentest::detail::team::Op::crash});
    (void)!::write(3, message.data(), message.size());
    std::_Exit(4);
}
[[using gentest: test("fails/crash_not_true")]]
inline void crash_not_true() {
    gentest::Team team;
    team.add<exits_as_if_crashed>().expect_crash();
    team.run();
}

#if defined(__linux__)
// Its pipe closes long before the system reports its end: it still has to free the memory. Linux closes the
// descriptor that was opened last first.
inline void dies_slowly(const std::filesystem::path &pipe, gentest::Barrier connected) {
    constexpr std::size_t size   = std::size_t{64} << 20U;
    const int             memory = ::memfd_create("large", 0);
    ASSERT_EQ(::ftruncate(memory, size), 0);
    auto *bytes = static_cast<char *>(::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0));
    for (std::size_t i = 0; i < size; i += 4096)
        bytes[i] = 1;
    (void)opened(pipe, O_WRONLY);
    connected.arrive_and_wait();
    std::raise(SIGTERM);
}
template <bool Expected> void slow_death(gentest::TemporaryDirectory &directory) {
    if (Expected)
        gentest::xfail("known");
    const auto pipe = directory.path() / "pipe";
    ASSERT_EQ(::mkfifo(pipe.c_str(), 0600), 0);
    gentest::Team team;
    auto          connected = team.barrier("connected");
    team.add<dies_slowly>(pipe, connected);
    team.add<reads_pipe>(pipe, connected);
    team.run();
}
[[using gentest: test("fails/slow_death")]] inline void slow_death_fails(gentest::TemporaryDirectory &directory) {
    slow_death<false>(directory);
}
[[using gentest: test("fails/xfail_slow_death")]] inline void slow_death_xfails(gentest::TemporaryDirectory &directory) {
    slow_death<true>(directory);
}

// Another thread ends the process while the function waits. The end of a wait that this explains is no mistake.
template <bool Planned> void dies_while_it_waits(const std::filesystem::path &pipe, gentest::Event<> first, gentest::Event<> second) {
    constexpr std::size_t size   = std::size_t{64} << 20U;
    const int             memory = ::memfd_create("large", 0);
    ASSERT_EQ(::ftruncate(memory, size), 0);
    auto *bytes = static_cast<char *>(::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0));
    for (std::size_t i = 0; i < size; i += 4096)
        bytes[i] = 1;
    (void)opened(pipe, O_WRONLY);
    std::thread([] {
        nap(100);
        if (Planned)
            gentest::crash();
        std::raise(SIGTERM);
    }).detach();
    first.wait();
    second.set();
}
inline void waits_after_the_end(const std::filesystem::path &pipe, gentest::Event<> first, gentest::Event<> second) {
    char byte = 0;
    ASSERT_EQ(::read(opened(pipe, O_RDONLY), &byte, 1), 0);
    second.wait();
    first.set();
}
template <bool Planned> void dies_waiting(const std::filesystem::path &directory) {
    const auto pipe = directory / "pipe";
    ASSERT_EQ(::mkfifo(pipe.c_str(), 0600), 0);
    gentest::Team team;
    auto          first  = team.event("first");
    auto          second = team.event("second");
    auto          dies   = team.add<dies_while_it_waits<Planned>>(pipe, first, second).named("dies");
    if (Planned)
        dies.expect_crash();
    team.add<waits_after_the_end>(pipe, first, second);
    team.run();
}
[[using gentest: test("fails/death_while_waiting")]] inline void death_while_waiting(gentest::TemporaryDirectory &directory) {
    dies_waiting<false>(directory.path());
}
[[using gentest: test("fails/crash_while_waiting")]] inline void crash_while_waiting(gentest::TemporaryDirectory &directory) {
    dies_waiting<true>(directory.path());
}

inline auto statusOf(std::int64_t process) -> std::string {
    std::ifstream status("/proc/" + std::to_string(process) + "/status");
    return {std::istreambuf_iterator<char>(status), {}};
}

// The system saves its core dump for a while, and only then tells how it ended.
inline void aborts_with_much_memory(gentest::Event<std::int64_t> self) {
    const std::vector<char> memory(std::size_t{64} << 20U, 'x');
    self.set(processId());
    if (memory.back() == 'x')
        std::abort();
}
// Longer than anybody waits for it, although none of this memory is in use.
inline void aborts_with_huge_memory(gentest::Event<std::int64_t> self) {
    constexpr std::size_t size   = std::size_t{4} << 30U;
    void                 *memory = ::mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (memory != MAP_FAILED)
        *static_cast<volatile char *>(memory) = 'x';
    self.set(processId());
    std::abort();
}
inline void fails_during_the_dump(gentest::Event<std::int64_t> other) {
    const auto process = other.wait();
    for (std::string text = "?"; !text.empty() && text.find("State:\tZ") == text.npos && text.find("CoreDumping:\t1") == text.npos;)
        text = statusOf(process);
    ASSERT_EQ(1, 2);
}
template <bool Expected, auto Aborts = &aborts_with_much_memory> void core_dump() {
    if (Expected)
        gentest::xfail("known");
    gentest::Team team;
    auto          process = team.event<std::int64_t>("process");
    team.add<Aborts>(process).named("aborts");
    team.add<fails_during_the_dump>(process);
    team.run();
}
[[using gentest: test("fails/core_dump")]] inline void            core_dump_fails() { core_dump<false>(); }
[[using gentest: test("fails/xfail_core_dump")]] inline void      core_dump_xfails() { core_dump<true>(); }
[[using gentest: test("fails/xfail_huge_core_dump")]] inline void huge_core_dump_xfails() { core_dump<true, &aborts_with_huge_memory>(); }

// Two processes have crashed, but halt before the system delivers the signals.
inline void crashes_when_resumed(gentest::Event<std::int64_t> self) {
    self.set(processId());
    hangs();
}
inline void crashes_others(gentest::Event<std::int64_t> first, gentest::Event<std::int64_t> second) {
    for (const auto process : {first.wait(), second.wait()}) {
        freezeProcess(process);
        while (statusOf(process).find("State:\tT") == std::string::npos) {}
        ASSERT_EQ(::syscall(SYS_tgkill, process, process, SIGABRT), 0);
    }
    ASSERT_EQ(1, 2);
}
[[using gentest: test("fails/xfail_pending_crashes")]]
inline void pending_crashes() {
    gentest::xfail("known");
    gentest::Team team;
    auto          first  = team.event<std::int64_t>("first");
    auto          second = team.event<std::int64_t>("second");
    team.add<crashes_when_resumed>(first).named("first");
    team.add<crashes_when_resumed>(second).named("second");
    team.add<crashes_others>(first, second);
    team.run();
}
#endif

// At a terminal, a team is in the background.
inline void uses_terminal() {
    std::puts("printed at the terminal");
    const int  terminal = ::open("/dev/tty", O_RDONLY);
    const auto count    = [&] {
        char byte = 0;
        return ::read(terminal, &byte, 1);
    }();
    EXPECT_EQ(count, -1);
}
[[using gentest: test("terminal")]]
inline void terminal() {
    gentest::Team team({.timeout = 5000ms});
    team.add<uses_terminal>();
    EXPECT_TRUE(team.run());
}

inline void runs_late_function() {
    gentest::Team team;
    fromLibrary<void(gentest::Team &)>("TEAM_TEST_LATE_LIBRARY", "addLate")(team);
    team.run();
}
[[using gentest: test("fails/late_function")]] inline void       late_function() { runs_late_function(); }
[[using gentest: test("fails/xfail_late_function")]] inline void late_function_xfails() {
    gentest::xfail("known");
    runs_late_function();
}
inline void                                                 breaks_channel() { (void)!::write(3, "\xff\xff\xff\xff", 4); }
[[using gentest: test("fails/broken_channel")]] inline void broken_channel() { run_one<breaks_channel>(); }
inline void                                                 closes_channel() {
    ::close(3);
    nap(50);
    killProcess(processId());
}
[[using gentest: test("fails/closed_channel")]] inline void closed_channel() { run_one<closes_channel>(); }
#endif

} // namespace team
