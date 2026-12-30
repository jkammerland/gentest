# Share a catalog and give each test a fresh cart

In [cases.hpp](cases.hpp), `add_item` and `empty_cart` read prices from the
same catalog. Each test gets its own cart, so adding an item in one test
leaves the other test's cart empty.

## Run the checkout tests together

From the repository root, build against [an installed gentest](../README.md).

```bash
cmake \
  -S examples/03_fixtures \
  -B build/fixtures \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest
cmake --build build/fixtures

runner=build/fixtures/fixtures_tests
"$runner" --filter='fixtures/checkout/*' --repeat=3 --shuffle
```

The two tests share one catalog across all three iterations.

## Run each test in its own process

CTest runs [all three tests](expected_tests.txt) separately. Each checkout
test gets its own catalog.

```bash
ctest \
  --test-dir build/fixtures \
  --output-on-failure
```

See [Fixtures](../../docs/fixtures.md) for lifetimes and setup, or
[Fixture allocation hooks](../../docs/fixtures_allocation.md) for fixtures
that need constructor arguments.
