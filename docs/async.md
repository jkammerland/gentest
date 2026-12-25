# Async tests

Use a coroutine to let other tests run while yours waits for a result.
Async tests are experimental. Benchmarks and jitter cases must be synchronous.

## Write your first async test

Return `gentest::awaitable<>` from the test. A helper that produces a value
puts its result type inside the angle brackets.

```cpp
#include "gentest/async.h"
#include "gentest/test.h"

#include <chrono>
#include <stop_token>
#include <utility>

namespace async_examples::cases {

using namespace gentest;
using namespace gentest::asserts;
using namespace gentest::async;

inline auto answer() -> awaitable<int> {
    co_await yield();
    co_return 42;
}

[[gentest::test]]
inline auto yield_and_return() -> awaitable<> {
    const int value = co_await answer();
    EXPECT_EQ(value, 42);
}

} // namespace async_examples::cases
```

In [this example](../examples/async/01_awaitables.hpp), `yield()` gives
other ready tests a turn. Awaiting `answer()` starts it and returns its
value or rethrows its exception. Without `co_await` it never runs, which
compilers report as a discarded result. Gentest discards the test's own return value.

`co_return` accepts a braced list. Unlike `return`, it also calls explicit
constructors: `co_return 5;` in an `awaitable<std::vector<int>>` returns five zeros.

To pause without blocking other tests, use `sleep_for()` for a duration or
`sleep_until()` for a deadline on `std::chrono::steady_clock`.

Await a result from one coroutine at a time, within the same test. An operation
hands over its result once, so call `answer()`, `wait_for()` or `when_all()` again
for each `co_await`. Awaiting the same object again throws `std::logic_error` once
its value has moved out.

For a library that delivers results through callbacks, [adapt the callback](#adapt-a-callback).

## Run operations concurrently

Use [`when_all()`](../examples/async/02_composition.hpp) to collect both results.

```cpp
auto [left, right] = co_await when_all(answer(), answer());
EXPECT_EQ(left + right, 84);
```

`when_all()` starts its operations and waits for every one to finish. The result
is an owning `std::tuple` in input order, even if completion order differs. A
void operation contributes `std::monostate`. If an operation throws, the others
run to completion before the first exception is rethrown. If one of them never
finishes, the case can't resume and its failure names that exception too. A
`wait_for()` around the join returns only its timeout and drops the exception.

`when_any()` selects the first value or exception, requests stop for the other
operations, and waits for all of them to finish. It then returns an owning
`std::variant` whose index identifies the winning input, or rethrows the winning
exception. A void result contributes `std::monostate`. Losing operations never
continue detached after the call returns.

Keep inputs passed by reference alive until the wait finishes. Both helpers
own temporary inputs and copy results returned by reference.

## Wait for events and results

Use an **event** when several tests need to observe the same value.
Use a **future** when one test takes ownership of a result.

```cpp
event<int> replies;
replies.set("request-1", 42);
const int value = co_await replies.wait("request-1");
EXPECT_EQ(value, 42);
```

An event remembers the value even if it arrives before the wait starts.
A wait returns a reference, so keep the event alive. Synchronize concurrent
access if another call to `set()` could replace the value.

A promise supplies a future's result. You can hand over a move-only value,
such as a unique pointer. See [events and futures](../examples/async/05_events.hpp).

```cpp
promise<int> reply;
auto result = reply.get_future();
reply.set_value(42);
const auto value = co_await std::move(result);
EXPECT_EQ(value, 42);
```

A future allows one active wait and one successful read. A timeout leaves
the result available. Dropping an unfinished promise or calling
`set_blocked(reason)` marks the waiting test as [blocked](reports.md).

## Limit how long a test waits

Use [`wait_for()`](../examples/async/03_cancellation.hpp) for a duration
or `wait_until()` for a deadline on `std::chrono::steady_clock`.

```cpp
using namespace std::chrono_literals;

event<int> replies;
auto result = co_await wait_for(replies.wait("missing"), 1ms);
EXPECT_TRUE(result.timed_out());
```

A timeout leaves the decision to fail or continue to the test. Check
`ready()` before reading `value()`. A result already available when the
wait begins wins even if the deadline has passed.

The deadline requests cancellation. Gentest still waits for the operation
to finish, so a slow or unresponsive operation can delay the test.

Canceling destroys nested coroutines recursively. In a Debug build with an 8 MiB
stack, a suspended chain of about 10,000 of them can overflow it; use a loop for
work that nests this deeply.

### Cancel a wait

Cancellation flows through nested coroutines and compositions. Event, future,
sleep and yield waits inherit that stop request and throw `operation_cancelled`
when cancelled. An explicit `std::stop_token` overrides the inherited one:

```cpp
event<int> pending;
std::stop_source stop;
stop.request_stop();
try {
    (void)co_await pending.wait("missing", stop.get_token());
} catch (const operation_cancelled &) {
    // Release application resources here.
}
co_await yield(std::stop_token{}); // Cleanup may need an uncancelled wait.
```

Use an empty token only for cleanup that must finish after cancellation.
A cancelled wait leaves the event or future usable, and you can await the same
wait again.

In builds without exceptions, use `when_all()` and waits without explicit
stop tokens. Racing operations, deadlines and token overloads require exceptions.

## Share a service between tests

In [04_fixtures.hpp](../examples/async/04_fixtures.hpp), each case gets a
fresh connection and shares a server with its suite.

```cpp
[[gentest::test]]
inline auto local_connection(Connection &connection, Server &server) -> awaitable<> {
    EXPECT_TRUE(connection.connected);
    EXPECT_EQ(server.port, 8080);
    co_return;
}
```

See [fixture setup and teardown](fixtures.md#setup-and-teardown) for the
hooks to use when synchronous and async cases share a fixture.

Stop outstanding work and join worker threads before destroying the fixture.

## Integrate an event loop

If your test drives the event loop, process one item at a time and
yield between items. For example, an Asio application can call
`io_context::poll_one()`. The [polling example](../examples/async/06_polling.hpp)
uses a queue owned by a shared fixture.

## Adapt a callback

When two tests share a loop, one test may process a reply intended for
the other. A **guarded continuation** remembers which test is waiting
and resumes it with that test's context.

The [worker example](../examples/async/07_worker.hpp) wraps a read callback
in an awaiter, an object you can use with `co_await`.

1. In `await_suspend()`, obtain a guarded continuation with
   `handle.promise().make_continuation()` or `make_continuation(handle, reason)`.
2. Bind a `noexcept` result receiver with
   `bind_continuation<Args...>(next, receiver)`. The receiver stores the result
   for `await_resume()`.
3. Give the bound callback to the backend, which can call it on any thread,
   even inline during registration. The runner takes the arguments and calls the
   receiver on its own thread with the case's context.
4. Return a value or throw an application exception from `await_resume()`.
   Make assertions in the resumed case.

The worker example passes a status and a `std::unique_ptr<int>` through this
handoff, and passes `next.stop_token()` to the worker so that a stop produces a
cancelled completion instead of a dropped callback. The handoff doesn't need a
[test context](logging_and_threads.md).

## Cancel a pending callback

When a read never receives a reply, the worker still needs to complete
the wait. The [cancellation example](../examples/async/08_callback_cancellation.hpp)
registers a stop callback that completes the read with a cancellation
result. The resumed awaiter throws `operation_cancelled` and releases
the registration.

Simply clearing the callback leaves the coroutine suspended. Cancel only
the pending read so other tests can keep using the same worker.

A threaded backend must also synchronize callback storage and keep buffers alive
until its I/O has stopped. A late guarded callback can safely submit owned
arguments but can't resume an abandoned coroutine; rejected arguments may be
destroyed on the producer thread.

## Scheduling and output

Ready continuations resume in FIFO order. Timers are checked before ready work
is resumed and while the runner waits for progress; they can't preempt a running
case. Each fixture group finishes all its async cases before the next group
starts, so don't make a case depend on a later group.

A case that is suspended with no ready work, timers, live continuations or
workers holding context guards can never resume. It fails with `cannot resume async test`,
followed by where it is suspended and what it waits for. For example, an event
that nothing will set fails this way. Use `promise::set_blocked()` when the case
should end as blocked instead.

These cases fail one at a time, in registration order. If destroying one completes
another case's wait, for example by dropping a promise, that case resumes. A case
registered before the one it depends on fails first, so don't rely on this.

Assertions, failures, skips and mock configuration belong to the case's own
coroutines. A worker thread needs a [test context](logging_and_threads.md)
only to log, to observe the case's stop or to publish progress with
`gentest::currentNotifier()`; guarded continuations need none.

In a terminal, runs with async cases show a live view; see
[Live output for async runs](logging_and_threads.md#live-output-for-async-runs).
When a progress watchdog is configured, each suspension of an async case can
renew the case's progress (see [Notifications](notifications.md)); the deadlines
on this page are independent of it.

## Manage callback lifetime

A `continuation_handle` represents one suspended operation. Each
`make_continuation()` call invalidates earlier handles. Copy one handle when
several callbacks compete to complete the same operation; at most one
completion is queued. The returned boolean means queued, not delivered or
successful.

The awaiter owns its handle. If `await_suspend()` returns `false`, or
registration throws, cancel the handle first (and release any backend resources
before rethrowing). Keep a local copy until registration succeeds, as the worker
example does. Awaiters that return a coroutine handle from `await_suspend()`
need no gentest-specific hook.

`continuation_handle::cancel()` retires that handle and its copies. It doesn't
cancel the backend or resume the coroutine, so backend cancellation needs its
own completion path. Cancelling after a successful `try_invoke()` also drops a
completion the runner hasn't delivered yet, so don't cancel a handle whose
completion the coroutine needs.

Callback arguments, including reference parameters, are copied or moved into
owned storage; `std::reference_wrapper` borrows its referent, which must outlive
delivery. Binding and registration may allocate and throw. An exception during
callback dispatch, including queue allocation, terminates the process.

A live guarded continuation keeps gentest waiting for external work; completing,
cancelling or dropping the last handle wakes the runner. A promise or event
alone doesn't: keep a continuation alive while external work runs, or bound the
wait with a deadline.

## Use an existing application executor

A fixture can borrow an executor that already belongs to the application. Give
the fixture a static setter:

```cpp
struct ApplicationExecutor; // The executor type your application already has.

namespace app {

struct [[gentest::fixture(global)]] Infrastructure {
    static void setExecutor(ApplicationExecutor &value) { executor = &value; }
    inline static ApplicationExecutor *executor = nullptr;
};

} // namespace app
```

Call the setter from your own `main()` before `run_all_tests()`, and keep the
executor alive until that call returns:

```cpp
// main.cpp: also include the headers that define ApplicationExecutor and app::Infrastructure.
#include "gentest/runner.h"

int main(int argc, char **argv) {
    ApplicationExecutor executor;
    app::Infrastructure::setExecutor(executor);
    return gentest::run_all_tests(argc, argv);
}
```

Cases in `app` and its child namespaces receive `app::Infrastructure&` as a
fixture parameter. Because you provide `main()`, link `gentest::gentest`
instead of `gentest::gentest_main`:

```cmake
target_link_libraries(my_tests PRIVATE gentest::gentest)
```
