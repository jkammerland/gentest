#pragma once

#include "journal.h" // The code under test.

#include <gentest/team.h>
#include <gentest/temporary_directory.h>
#include <gentest/test.h>
#include <numeric>

namespace team_examples {
using namespace gentest::asserts;

// Two processes and an event.

inline void writer(const std::filesystem::path &file, gentest::Event<> written) {
    journal::append(file, "colour=red");
    written.set();
}

inline void reader(const std::filesystem::path &file, gentest::Event<> written) {
    written.wait();
    EXPECT_EQ(journal::entries(file), std::vector<std::string>{"colour=red"});
}

[[gentest::test]]
inline void reader_sees_entry(gentest::TemporaryDirectory &work) {
    const auto    file = work.path() / "journal";
    gentest::Team team;
    auto          written = team.event("written");
    team.add<writer>(file, written);
    team.add<reader>(file, written);
    team.run();
}

// A process that crashes.

inline void crashing_writer(const std::filesystem::path &file, gentest::Event<> written) {
    journal::append(file, "colour=red");
    written.set();
    gentest::crash();
}

[[gentest::test]]
inline void entry_survives_crash(gentest::TemporaryDirectory &work) {
    const auto    file = work.path() / "journal";
    gentest::Team team;
    auto          written = team.event("written");
    team.add<crashing_writer>(file, written).expect_crash();
    team.add<reader>(file, written);
    team.run();
}

// Several workers that share jobs.

struct Job {
    int              id = 0;
    std::vector<int> numbers;
};
struct Result {
    int id  = 0;
    int sum = 0;
};

inline void producer(gentest::Channel<Job> jobs) {
    for (int id = 0; id < 20; ++id)
        jobs.send({.id = id, .numbers = {id, id, 1}});
    jobs.close();
}

inline void worker(gentest::Barrier ready, gentest::Channel<Job> jobs, gentest::Channel<Result> results) {
    ready.arrive_and_wait();
    while (const auto job = jobs.receive())
        results.send({.id = job->id, .sum = std::accumulate(job->numbers.begin(), job->numbers.end(), 0)});
}

inline void collector(gentest::Channel<Result> results) {
    for (int i = 0; i < 20; ++i) {
        const auto result = results.receive();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->sum, 2 * result->id + 1);
    }
}

[[gentest::test]]
inline void workers_share_jobs() {
    gentest::Team team;
    auto          ready   = team.barrier("ready");
    auto          jobs    = team.channel<Job>("jobs");
    auto          results = team.channel<Result>("results");
    team.add<producer>(jobs);
    for (int number = 0; number < 3; ++number)
        team.add<worker>(ready, jobs, results).named("worker " + std::to_string(number));
    team.add<collector>(results);
    team.run();
}
} // namespace team_examples
