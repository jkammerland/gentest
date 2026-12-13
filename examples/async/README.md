# Async tests

From the repository root, build against your [gentest installation](../README.md).

```bash
cmake -S examples/async \
    -B build/examples/async \
    -G Ninja \
    -DCMAKE_PREFIX_PATH=/path/to/gentest/install
cmake --build build/examples/async
ctest --test-dir build/examples/async \
    --output-on-failure
```

## Run one example

```bash
tests=build/examples/async/gentest_async

# Await a result.
"$tests" --run=async_examples/cases/yield_and_return

# Try the timeout and cancellation cases.
"$tests" --filter='async_examples/waits/*'
```

## Find an example

| Task | Source |
| --- | --- |
| Return a value from a coroutine | [Awaitables](01_awaitables.hpp) |
| Wait for all results or take the first | [Composition](02_composition.hpp) |
| Set a deadline or cancel a wait | [Cancellation](03_cancellation.hpp) |
| Share a server across tests | [Fixtures](04_fixtures.hpp) |
| Pass a result between operations | [Events and futures](05_events.hpp) |
| Run your own event loop | [Polling](06_polling.hpp) |
| Resume a test from another thread | [Worker callbacks](07_worker.hpp) |
| Cancel a read that never completes | [Callback cancellation](08_callback_cancellation.hpp) |

[Async guide](../../docs/async.md) · [All test names](expected_tests.txt)
