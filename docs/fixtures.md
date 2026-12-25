# Fixtures

A **fixture** is an object gentest passes to your test. Start with a fresh
object for each test. Share data that is expensive to prepare and safe to reuse.

## A first example

Give each test an empty shopping cart. Use this as `cases.hpp` in the
[quick start project](../README.md#quick-start).

```cpp
#pragma once

#include "gentest/test.h"

#include <vector>

namespace shop {

struct Cart {
    std::vector<int> items;
};

[[gentest::test]]
inline void add_item(Cart &cart) {
    cart.items.emplace_back(10);
    gentest::expect_eq(cart.items.size(), 1u);
}

[[gentest::test]]
inline void starts_empty(Cart &cart) {
    gentest::expect_true(cart.items.empty());
}

} // namespace shop
```

The `Cart &cart` parameter tells gentest what to create. By default, each
test gets its own **local fixture**. Even if `add_item` runs first,
`starts_empty` gets an empty cart.

## Share a catalog across tests

Suppose loading prices is expensive. Add these two tests to the same header.
They share one `Catalog` (a **suite fixture**) and each gets its own `Cart`.

```cpp
namespace shop {

struct [[gentest::fixture(suite)]] Catalog {
    std::vector<int> prices{10, 20};
};

namespace checkout {

[[gentest::test]]
inline void add_from_catalog(Cart &cart, Catalog &catalog) {
    cart.items.emplace_back(catalog.prices.front());
    gentest::expect_eq(cart.items.front(), 10);
}

[[gentest::test]]
inline void total_two_items(Cart &cart, Catalog &catalog) {
    cart.items.emplace_back(catalog.prices.front());
    cart.items.emplace_back(catalog.prices.back());

    gentest::expect_eq(cart.items.size(), 2u);
    gentest::expect_eq(cart.items[0] + cart.items[1], 30);
}

} // namespace checkout
} // namespace shop
```

Keep the cart local. If both tests added items to the same cart, the
second test would inherit the first test's purchases.

## Lifetimes

| Lifetime | Declaration | Who shares the object? |
|---|---|---|
| Local | `struct Cart` | Each test gets a fresh object every time it runs. |
| Suite | `struct [[gentest::fixture(suite)]] Catalog` | Tests in the fixture's C++ namespace and its nested namespaces. |
| Global | `struct [[gentest::fixture(global)]] Catalog` | Tests across all namespaces if you declare the fixture at global scope. |

### Where shared fixtures are visible

Declare a suite fixture in the closest named namespace shared by its users.
Here, tests in `shop` and `shop::checkout` can use `shop::Catalog`. Tests in
a separate `warehouse` namespace cannot.

If `warehouse` also needs those prices, move `Catalog` outside `namespace shop`
and mark it `[[gentest::fixture(global)]]`. A global fixture declared inside
a namespace is still limited to that namespace and its descendants.
In a [named module](modules.md#export-what-codegen-registers), export the fixture type.

To share an instance of a class template, derive a struct from it. The fixture
attribute needs a single type and cannot mark the template itself.

```cpp
template <typename T>
struct Table {
    std::vector<T> rows;
};

struct [[gentest::fixture(suite)]] PriceTable : Table<int> {};

[[gentest::test]]
inline void starts_empty(PriceTable &table) {
    gentest::expect_eq(table.rows.size(), 0u);
}
```

## Repeat the checkout tests

After configuring the project, build it and run just the two checkout tests
three times.

```bash
cmake --build build
./build/my_tests --filter='shop/checkout/*' --repeat=3
```

The two tests use **six carts and one catalog**. Each test gets a fresh
cart every time. Both reuse the same catalog across all three iterations.

Each call to `gentest::run_all_tests()` gets fresh suite and global fixtures.
If [your own main](runner_api.md) calls it twice in a loop, gentest tears
down the first catalog before the second call begins.

[CTest](discover_tests.md) runs each discovered test in a separate process,
so each checkout test gets its own catalog.
[Supervised death tests](death_tests.md) also run in separate processes.

### Case order with shared fixtures

Shuffle the checkout tests to check that neither relies on going first.

```bash
./build/my_tests --filter='shop/checkout/*' --shuffle --repeat=3
```

Within a suite, gentest runs tests without shared fixtures first, then suite
fixture groups, then global fixture groups. The first shared fixture parameter
determines the group. Shuffling changes the order within each group.
See [how to replay a shuffled run](runner_workflows.md#shuffle-and-repeat).

[Try the complete fixtures example](../examples/fixtures/).

## Fixture parameters

A test can mix fixtures with [generated values](parameters.md). Gentest
uses the values you supply, then respects any default arguments on the
other parameters. It treats the remaining parameters as fixtures.

| Parameter | What the case receives |
|---|---|
| `T&` | A reference to the instance. |
| `T*` | A pointer to the instance. |
| `std::shared_ptr<T>` | Shared ownership of the instance. |

Each form also accepts a const fixture, for example `const Catalog&` or
`std::shared_ptr<const Catalog>`. Type aliases work too. The fixture type itself
needs a name that other files can use, so declare it outside anonymous
namespaces.
An [async case](async.md#share-a-service-between-tests) can take one
shared fixture at most. Synchronous cases can take several.

Give the fixture a default constructor or provide an
[allocation hook](fixtures_allocation.md) for custom construction or ownership.
For existing member tests, see [Deprecations](../DEPRECATIONS.md).

## Setup and teardown

Use `setUp()` to prepare a fixture and `tearDown()` to clean up or check its
final state. Add this local fixture to the shop example to check that a
borrowed item goes back into stock.

```cpp
#include "gentest/fixture.h"

namespace shop {

struct Stock : gentest::FixtureSetup, gentest::FixtureTearDown {
    int available = 0;

    void setUp() override { available = 10; }
    void tearDown() override { gentest::expect_eq(available, 10); }
};

[[gentest::test]]
inline void return_item(Stock &stock) {
    --stock.available;
    gentest::expect_eq(stock.available, 9);
    ++stock.available;
}

} // namespace shop
```

When a test takes several local fixtures, gentest calls `setUp()` in
parameter order and `tearDown()` in reverse order. A fixture that entered
setup gets teardown even if setup failed. Later fixtures that never entered
setup get neither hook.

[Benchmarks and jitter cases](benchmarks.md) prepare their fixtures before
the timed loop and tear them down afterwards.

### When shared fixtures are set up

Gentest sets up a shared fixture when the first selected test needs it,
before setting up that test's local fixtures. Running only `shop/add_item`
never creates the catalog.

A test [marked `skip`](assertions.md#static-skip) needs no fixtures. A test
that skips at runtime may already have initialized one.

Gentest attempts setup once per shared fixture, even if it fails. Before
`gentest::run_all_tests()` returns, it tears down shared fixtures in reverse
setup order and releases each instance after its hook.
[Hand-written cases](runner_api.md#run-hand-written-cases) participate when
their metadata names the fixtures they use.

For preparation that must run even when no test needs a fixture, put it
in [your own main](runner_api.md) before calling the runner.

### Async setup and teardown

For coroutine hooks, derive from `gentest::AsyncFixtureSetup` or
`gentest::AsyncFixtureTearDown` and return `gentest::awaitable<void>`.
Shared fixtures run these hooks for any case. Synchronous cases skip the
async hooks of local fixtures, so use synchronous hooks for local fixtures
that both kinds of cases need.

If fail-fast cancels an async case during setup or the case body, or the case can
never resume, gentest destroys the body's local objects and then runs the normal
teardown hooks of the local fixtures that entered setup, including timer waits.
If the case has called `gentest::current_context()`, for example to give a worker
its [context guard](logging_and_threads.md#when-the-case-ends), teardown runs
first so that it can stop that worker.

If the body joins a thread, for example through a local `std::jthread` or
`std::async` future, stop that thread in the body too. `tearDown()` normally runs
only after the join, and gentest can't see a thread that never uses the context.

If cancellation interrupts a teardown hook, gentest abandons the suspended hook
and attempts each remaining hook once in reverse order. Those hooks can complete
immediately ready work. A hook that waits for a timer or external completion, or
keeps yielding indefinitely, gives way to the next fixture.

## When a fixture fails

| Failure | Effect | Cleanup |
|---|---|---|
| Local allocation | The case fails. | No instance to tear down. |
| Local `setUp()` | The case fails. | The fixture's `tearDown()` runs. |
| Shared allocation | Dependent cases are [blocked](reports.md) and the run fails. | No instance to tear down. |
| Shared `setUp()` | Dependent cases are blocked and the run fails. | The fixture is torn down at the end of the run. |

A failed shared `tearDown()` fails the run.

A blocked case names one reason. The error for the run lists every failure that
the shared fixture recorded, followed by the exception, if it threw one.

Conflicting registrations of one shared fixture, for example with two
different lifetimes, are an error for the whole run.

Cases in an executable and in a shared library can use the same shared fixture
and get one instance. The runner recognizes the fixture by its type. In a build
without RTTI, give the fixture default symbol visibility. A Windows DLL always
needs RTTI for this.

## Temporary directories

Take a `gentest::TemporaryDirectory&` parameter for a case that writes files.
Gentest creates a fresh directory under the system temporary directory
each time the test runs.
`path()` returns its absolute path while the fixture is active.

```cpp
#pragma once
#include "gentest/temporary_directory.h"
#include "gentest/test.h"

#include <filesystem>
#include <fstream>

namespace files {

[[gentest::test]]
inline void writes_output(gentest::TemporaryDirectory &workspace) {
    workspace.keepOnFailure();
    const auto output = workspace.path() / "result.txt";
    std::ofstream(output) << "ok\n";
    gentest::expect_true(std::filesystem::is_regular_file(output));
}

} // namespace files
```

In a [named module](modules.md#export-what-codegen-registers), use
`export import gentest;` to expose the fixture type to the generated code.

Creation reserves the directory atomically across processes. On POSIX, Gentest
creates it with mode `0700`. On Windows filesystems with ACL support, Gentest
grants the owner and SYSTEM access. Files and directories created inside the
temporary directory inherit those permissions.

Gentest removes the directory and its contents after the fixture hooks run.
Call `keepOnFailure()` to keep it when the case encounters an assertion failure
or an unhandled exception, including failures in teardown and expected failures.
Gentest prints retained paths to stderr and reports cleanup errors as case
failures. A process killed before cleanup can leave its directory behind.

## Dependencies between shared fixtures

A synchronous test can take two shared fixtures as parameters. Sometimes
one fixture needs the other before the test starts. Here, the cache needs
a connected database during setup.

This example uses an **unstable internal API** that can change in any release.

```cpp
#pragma once

#include "gentest/detail/generated_runtime.h"
#include "gentest/runner.h"

#include <memory>
#include <string>

namespace app {

struct [[gentest::fixture(global)]] Database : gentest::FixtureSetup {
    bool connected = false;

    void setUp() override { connected = true; }
};

struct [[gentest::fixture(suite)]] Cache : gentest::FixtureSetup {
    std::shared_ptr<Database> db;

    void setUp() override {
        using gentest::detail::SharedFixtureScope;
        std::string error;
        db = gentest::detail::get_shared_fixture_typed<Database>(SharedFixtureScope::Global, "app", "app::Database", error);
        gentest::require(db != nullptr, error);
    }
};

[[gentest::test]]
inline void cached_lookup(Cache &cache) {
    gentest::expect(cache.db->connected, "the database is set up before the cache");
}

} // namespace app
```

The database finishes setup before the cache uses it and remains
available through cache teardown. A dependency cycle returns a null
pointer and an error. Acquire dependencies during setup. Neither teardown
nor a timed call can initialize another shared fixture.
