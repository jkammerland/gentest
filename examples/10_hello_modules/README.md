# Hello: a named module

[cases.cppm](cases.cppm) exports two tests in a single module.

## Build and run

[Install gentest with public modules](../../docs/modules.md#build-gentest-with-its-module-interfaces)
and run these commands from the repository root.

```bash
cmake \
  -S examples/10_hello_modules \
  -B build/hello_modules \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest
cmake --build build/hello_modules
ctest \
  --test-dir build/hello_modules \
  --output-on-failure
```
