# Fixtures

Use a **fixture** when several tests need the same preparation.
Start with a fresh object per test. Share expensive state only when the
tests can use it in any order.

## A first example

Give each checkout test an empty shopping cart by taking a `Cart &`
parameter. The two tests can run in either order.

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
    cart.items.push_back(10);
    gentest::expect_eq(cart.items.size(), 1u);
}

[[gentest::test]]
inline void starts_empty(Cart &cart) {
    gentest::expect_true(cart.items.empty());
}

} // namespace shop
```

## Share a catalog across tests

Add these checkout tests to the same header. In one run, the tests
share a single `Catalog` (**suite fixture**). Each test starts with its own
empty `Cart` (**local fixture**).

```cpp
namespace shop {

struct [[gentest::fixture(suite)]] Catalog {
    std::vector<int> prices{10, 20};
};

namespace checkout {

[[gentest::test]]
inline void add_from_catalog(Cart &cart, Catalog &catalog) {
    cart.items.push_back(catalog.prices.front());
    gentest::expect_eq(cart.items.front(), 10);
}

[[gentest::test]]
inline void total_two_items(Cart &cart, Catalog &catalog) {
    cart.items.push_back(catalog.prices.front());
    cart.items.push_back(catalog.prices.back());

    gentest::expect_eq(cart.items.size(), 2u);
    gentest::expect_eq(cart.items[0] + cart.items[1], 30);
}

} // namespace checkout
} // namespace shop
```

[Build the fixtures example](../examples/fixtures) to try both lifetimes.

## Lifetimes

| Lifetime | Declared with | Instances |
|---|---|---|
| local | no attribute | A fresh instance every time the case runs, including each [occurrence](command_line.md) under `--repeat`. |
| suite | `[[gentest::fixture(suite)]]` on the type | One instance per run, shared by the cases in the fixture's namespace and its nested namespaces. |
| global | `[[gentest::fixture(global)]]` on the type | One instance per run, shared by every case that uses it. |

Suite and global fixtures are **shared fixtures**. Sharing ends when
the runner returns. [CTest discovery](discover_tests.md) and
[supervised death tests](death_tests.md) run cases in separate processes,
so a shared fixture cannot persist across them.

## Fixture parameters

A parameter receives [generated values](parameters.md) if you supply
them. Otherwise it keeps its default argument if it has one. All other
parameters are fixtures.

Use free functions with fixture parameters. For existing member tests,
see [Deprecations](../DEPRECATIONS.md).

Declare a fixture parameter in one of these forms:

| Parameter | What the case receives |
|---|---|
| `T&` | A reference to the instance. |
| `T*` | A pointer to the instance. |
| `std::shared_ptr<T>` | Shared ownership of the instance. |

Type aliases work too. A case can mix local fixtures and generated values.
An [async case](async.md#share-a-service-between-tests) can take one
shared fixture at most. Synchronous cases can take several.

Give the fixture a default constructor or provide an
[allocation hook](fixtures_allocation.md) for custom construction or ownership.

## Where shared fixtures are visible

Declare the fixture in a header in the closest namespace shared by its users.
In the [checkout example](#share-a-catalog-across-tests), `shop::checkout` can use `shop::Catalog`.
A sibling of `shop` cannot.

A suite fixture needs a named namespace. To share a fixture across all
namespaces, declare a global fixture at global scope. In a [named module](modules.md),
export the fixture type.

## Setup and teardown

To prepare inputs or check the final state, include `gentest/runner.h`
and implement `gentest::FixtureSetup`, `gentest::FixtureTearDown` or both.
Hooks can use assertions. For example, verify that each test returns any
borrowed items before it finishes.

```cpp
#include "gentest/runner.h"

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

For coroutine hooks, derive from `gentest::AsyncFixtureSetup` or
`gentest::AsyncFixtureTearDown` and return `gentest::awaitable<void>`.
Shared fixtures run these hooks for any case. Synchronous cases skip the
async hooks of local fixtures, so use synchronous hooks for local fixtures
that both kinds of cases need.

The runner prepares shared fixtures before the case and calls local
`setUp()` hooks in parameter order. After the case it calls local
`tearDown()` hooks in reverse order. A failed setup still gets teardown.
Later fixtures that never entered setup get neither hook.

If fail-fast cancels an async case during setup or the case body, the local
fixtures that entered setup run their normal teardown hooks, including timer
waits. If cancellation interrupts a teardown hook, gentest abandons the
suspended hook and attempts each remaining hook once in reverse order. Those
hooks can complete immediately ready work. A hook that waits for a timer or
external completion, or keeps yielding indefinitely, gives way to the next
fixture.

Benchmark and jitter cases set up their fixtures before the timed loop and tear
them down after it; see [Benchmarks and jitter](benchmarks.md).

## Temporary directories

Take a `gentest::TemporaryDirectory&` parameter for a case that writes files.
Each invocation gets a fresh directory under the system temporary directory.
`path()` returns its absolute path while the fixture is active.
For a case declared in a named module, use `export import gentest;` to make
the fixture type visible to the generated registration source. See
[Export what codegen registers](modules.md#export-what-codegen-registers).

```cpp
#pragma once
#include "gentest/temporary_directory.h"
#include "gentest/test.h"

#include <filesystem>
#include <fstream>

namespace files {

[[gentest::test]] inline void writesOutput(gentest::TemporaryDirectory& workspace) {
    workspace.keepOnFailure();
    const auto output = workspace.path() / "result.txt";
    std::ofstream(output) << "ok\n";
    gentest::expect_true(std::filesystem::is_regular_file(output));
}

} // namespace files
```

Creation reserves the directory atomically across processes. On POSIX, Gentest
creates it with mode `0700`. On Windows filesystems with ACL support, Gentest
grants the owner and SYSTEM access. Files and directories created inside the
temporary directory inherit those permissions.

Gentest removes the directory and its contents after the fixture hooks run.
Call `keepOnFailure()` to keep it when the case encounters an assertion failure
or an unhandled exception, including failures in teardown and expected failures.
Gentest prints retained paths to stderr and reports cleanup errors as case
failures. A process killed before cleanup can leave its directory behind.

## When shared fixtures are set up

The first selected case that needs a shared fixture triggers its setup.
A case [marked `skip`](assertions.md) needs no fixtures. A runtime skip can
leave an initialized fixture for later cases, including repeats.

Setup runs at most once per invocation, even if it fails. At the end
of the invocation, gentest tears down the fixtures in reverse setup
order and releases each instance after its hook. [Hand-written cases](runner_api.md)
participate when their metadata names the fixtures they use.

For preparation that must run even when no case needs a fixture, put it
in [your own main](runner_api.md) before calling the runner.

## When a fixture fails

| Failure | Effect | Cleanup |
|---|---|---|
| Local allocation | The case fails. | No instance to tear down. |
| Local `setUp()` | The case fails. | The fixture's `tearDown()` runs. |
| Shared allocation | Dependent cases are [blocked](reports.md) and the run fails. | No instance to tear down. |
| Shared `setUp()` | Dependent cases are blocked and the run fails. | The fixture is torn down at the end of the run. |

A failed shared `tearDown()` fails the run.

Conflicting registrations of one shared fixture, for example with two
different lifetimes, are an error for the whole run.

## Dependencies between shared fixtures

The setup of one shared fixture can use another shared fixture. The only way to
do this is an unstable internal API, `gentest::detail::get_shared_fixture_typed`,
which can change in any release:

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
        // Unstable internal API. Arguments: the lifetime, the requesting suite
        // and the fixture's qualified name.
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

## Case order with shared fixtures

Within a suite, the cases without shared fixtures run first. The cases with
shared fixtures follow, grouped by their first shared fixture parameter: the
groups of suite fixtures, then the groups of global fixtures. `--shuffle`
shuffles the cases within each group and never mixes groups; see
[Running, debugging, and replaying tests](runner_workflows.md).
