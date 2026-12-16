# Hello: a named module

Export test declarations in [cases.cppm](cases.cppm) and write their bodies
in [cases_impl.cpp](cases_impl.cpp). The bodies only need assertions, so the
implementation imports `gentest.assertions`.

[The CMake target](CMakeLists.txt) puts the interface in the module file set
and compiles the implementation as an ordinary source. Editing a test body
then skips registration.

## Build and run

[Install gentest with public modules](../../docs/modules.md#build-gentest-with-its-module-interfaces)
and run these commands from the repository root.

```bash
cmake -S examples/hello_modules -B build/examples/hello_modules \
    -G Ninja \
    -DCMAKE_PREFIX_PATH=/path/to/gentest/install
cmake --build build/examples/hello_modules
ctest --test-dir build/examples/hello_modules --output-on-failure
```

Change the expected sum in `cases_impl.cpp`, then repeat the build and test
commands to see the failure in `hello_modules/addition`.
