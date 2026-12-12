# Fixture allocation hooks

If a fixture needs constructor arguments, supply a static
`gentest_allocate()` function. Use the same hook for custom cleanup
or shared ownership. [Fixture lifetime](fixtures.md#lifetimes) still
determines when gentest requests and releases the instance.

## Pass constructor arguments

`Connection` needs a host name. Return a `std::unique_ptr` to give
gentest ownership of the new connection.

```cpp
#pragma once

#include "gentest/runner.h"

#include <memory>
#include <string>
#include <utility>

namespace alloc {

struct Connection {
    explicit Connection(std::string host) : host(std::move(host)) {}

    static std::unique_ptr<Connection> gentest_allocate() { return std::make_unique<Connection>("localhost"); }

    std::string host;
};

[[gentest::test]]
inline void connects_to_localhost(Connection &connection) {
    gentest::expect_eq(connection.host, "localhost");
}

} // namespace alloc
```

## Choose ownership

The hook's return type controls how gentest releases the object.
A case can use [any fixture parameter form](fixtures.md#fixture-parameters).
Even if the hook returns a unique pointer, a `std::shared_ptr<T>`
parameter shares ownership and preserves your deleter.

| Return type | Ownership |
|---|---|
| `std::unique_ptr<T>` | gentest owns the instance and deletes it. |
| `std::unique_ptr<T, D>` | gentest owns the instance and releases it with your deleter `D`. |
| `std::shared_ptr<T>` | gentest shares ownership with any other holder of the pointer. |
| `T*` | The object must come from `new`. gentest adopts it and deletes it, as if the hook had returned `std::unique_ptr<T>`. |

The pointer may point to a class derived from `T`. gentest destroys the object
through the type the hook returned, so a hook that returns `Derived*` for a
fixture `Base` deletes a `Derived`, even if `Base` has no virtual destructor.

## Choose settings by suite

Accept a `std::string_view` when construction depends on the fixture's
declaring suite. A fixture in `namespace fx::shared` receives `"fx/shared"`.
Local and global fixtures receive an empty string.

```cpp
#pragma once

#include "gentest/runner.h"

#include <memory>
#include <string>
#include <string_view>

namespace suite_fx {

struct [[gentest::fixture(suite)]] SuiteFx {
    std::string created_for;

    static std::unique_ptr<SuiteFx> gentest_allocate(std::string_view suite) {
        // suite is the fixture's suite name, here "suite_fx".
        auto fx         = std::make_unique<SuiteFx>();
        fx->created_for = std::string(suite);
        return fx;
    }
};

[[gentest::test]]
inline void knows_its_suite(SuiteFx &fx) {
    gentest::expect_eq(fx.created_for, "suite_fx");
}

} // namespace suite_fx
```

## Check which hook runs

- With both overloads, suite fixtures use `gentest_allocate(std::string_view)`.
  Local and global fixtures use `gentest_allocate()`.
- A single valid overload serves all lifetimes.
- If neither static call is valid, gentest falls back to `new T()`.
  For example, a hook taking `const std::string&` can be silently ignored
  when the fixture has a default constructor.
- A callable hook must return one of the pointer types above.

## Handle allocation failures

A null pointer or an exception from construction or allocation leaves
no instance to tear down. A local failure fails the case. A shared
failure blocks dependent cases and fails the run. See
[fixture failures](fixtures.md#when-a-fixture-fails) for cleanup after
a failed `setUp()`.
