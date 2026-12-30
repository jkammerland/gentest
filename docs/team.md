# Tests with several processes

Use `gentest::Team` to run functions of one test in processes of their own.
They can wait for each other, exchange values and crash, and the test has one
result. It works on Linux, macOS and Windows.

## Two processes and an event

The [team example](../examples/12_team/) tests a file that several programs append
to. From the repository root, with gentest installed and visible to CMake:

```bash
cmake \
  -S examples/12_team \
  -B build/team \
  -G Ninja
cmake --build build/team
ctest \
  --test-dir build/team \
  --output-on-failure
```

Your own test target needs nothing beyond `gentest::gentest_main`.

```cpp
#include "journal.h" // The code under test.

#include <gentest/team.h>
#include <gentest/temporary_directory.h>
#include <gentest/test.h>

using namespace gentest::asserts;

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
```

`add<writer>(file, written)` adds one process that calls `writer(file, written)`.
Nothing starts before `run()`, which waits until every process is gone. A failed
check names the process that it was in. If `append()` wrote `color=red`, this
test would report:

```text
[ FAIL ] reader_sees_entry :: 1 issue(s) (9 ms)
[reader] EXPECT_EQ    failed at cases.hpp:22: lhs=["color=red"], rhs=["colour=red"]; ...
```

`run()` also returns whether everything was right, in case the test has more to
do afterwards. In an [async test](async.md), `co_await team.run_async()` lets
other tests continue meanwhile.

## Add a function several times

The functions are plain functions that return `void`. They take any arguments
that [can be sent](#what-can-be-sent), so a loop can start one function with a
different number, port or path each time. `named()` tells them apart in reports.

```cpp
// This example assumes you define worker(number, jobs).
for (int number = 0; number < 3; ++number)
    team.add<worker>(number, jobs).named("worker " + std::to_string(number));
```

Without `named()`, a process has its function's name, then `worker#2` and so on.

## Events, channels and barriers

Make them in the test and pass them to the functions that need them.

| Type | Use |
| --- | --- |
| `Event<T>` | `set(value)` once. Every `wait()` returns that value, also later ones. `Event<>` has no value. |
| `Channel<T>` | `send(value)`. Each value goes to one `receive()`, in the order they were sent. After `close()`, `receive()` returns the values that are left, then an empty optional. |
| `Barrier` | `arrive_and_wait()` returns once every process that was given the barrier has arrived. It can be used again. |

An event can carry what a process finds out, such as the port of a server:

```cpp
// The application under test provides kv::Server and kv::get.
inline void server(gentest::Event<int> port) {
    kv::Server kv;
    port.set(kv.port());
    kv.serveOne();
}

inline void client(gentest::Event<int> port) {
    EXPECT_EQ(kv::get(port.wait(), "colour"), "red");
}
```

A channel can share work. Here each job goes to one of the workers:

```cpp
// Job and Result are the example's message types. Result holds an id and a sum.
struct Job {
    int              id = 0;
    std::vector<int> numbers;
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
```

A channel can be closed once, and nobody can send after that. When several
processes send, as the workers do here, let the receiver count:

```cpp
inline void collector(gentest::Channel<Result> results) {
    for (int i = 0; i < 20; ++i) {
        const auto result = results.receive();
        ASSERT_TRUE(result.has_value());
        EXPECT_EQ(result->sum, 2 * result->id + 1);
    }
}
```

`send()` waits while a channel is full. `team.channel<Job>("jobs", 4)` makes one
with room for 4 values instead of 1024.

Only the thread that runs the function can use events, channels and barriers.

### What can be sent

Arguments and values can be:

- integers, `float`, `double`, `bool`, enums and `std::chrono` durations;
- `std::string` and `std::filesystem::path`;
- `std::array`, `std::vector`, `std::deque`, `std::list`, sets and maps, also the
  unordered ones;
- `std::optional`, `std::variant`, `std::pair` and `std::tuple`;
- plain structs of these, with up to 24 members.

Anything else doesn't compile, such as a pointer, a view, a C array,
`long double`, or a class with private members or a base class. Events, channels
and barriers can only be arguments.

A value can take up to 16 MiB and nest up to 100 levels of structs and
containers. An integer parameter that can't hold its number fails the test.

## Crash a process

`gentest::crash()` ends a process at once, without destructors, exit handlers or
flushed streams. `expect_crash()` tells the test that this must happen.

```cpp
// journal::append comes from the example's journal.h.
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
```

The test fails if the function returns or ends in any other way. To check that
code aborts by itself, write a [death test](death_tests.md).

## When a team fails

- **A check fails.** After `EXPECT_*`, the function and the others continue.
  After `ASSERT_*` or an exception, the others are stopped.
- **A process crashes or exits** before its function returns, or fails while it
  exits. The others are stopped, because they may depend on it.
- **A wait can't end,** because every process that could end it has returned or
  waits too. The test fails at once and lists what each process does:

  ```text
  [client] waits for event 'port' at cases.hpp:12, but nobody can end that wait:
    server: returned
    client: waiting for event 'port' at cases.hpp:12
  ```

- **The time is up.** `gentest::Team team({.timeout = 5s})` changes the limit of
  30 s for the whole run.
- **Something is left over or misused,** such as a value that nobody received,
  an event that is set twice, or a team that is never run.

`gentest::xfail()` in the test covers failed checks and exceptions, but not a
crash, a wait that can't end or a mistake. A process that exits by itself is
never covered, so stop a function with `ASSERT_*` or an exception instead.
`gentest::skip()` in a function skips the test if nothing else failed.

## What runs where

- **Fixtures** belong to the test. Pass what the functions need, such as a path.
- **`main()`** runs in every process as far as `gentest::run_all_tests()`, with
  the arguments of the test run. A custom `main()` must not do work there that
  only one process may do, or close descriptors that it didn't open. Global
  variables aren't shared.
- **Output** of all processes goes to the test run's. `gentest::log()` in a
  function logs in the test. [Records](recording.md) belong in the test.
- **Programs** that a function starts are killed with the team. To start one and
  check its result, a function can use [`gentest::Process`](process.md).
- **Killing the test run** ends its processes too. On Linux and macOS, a program
  that leaves its process group survives.
- **Progress reports** to a [watchdog](notifications.md) come from the test, not
  from a function. For a team that takes longer than the watchdog allows, call
  `(void)gentest::currentNotifier().allowSilenceFor(20s)` before `run()`.
- **Files** of a process that is stopped or crashes stay, so make a
  [temporary directory](fixtures.md#temporary-directories) in the test, not in a
  function.

With [named modules](modules.md), include `<gentest/team.h>` in the global module
fragment, because `import gentest;` doesn't provide it.
