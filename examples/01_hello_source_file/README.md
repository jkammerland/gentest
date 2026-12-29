# Hello: header and source file

This example declares its cases in a header and defines them in a `.cpp` file.
[cases.hpp](cases.hpp) holds the annotated declarations;
[cases.cpp](cases.cpp) includes it and defines the functions. The target lists
both files. Codegen reads the declarations in the header and adds generated
registration sources to the target.

Build it against an installed gentest:

```bash
cmake \
  -S examples/01_hello_source_file \
  -B build/hello_source_file \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest
cmake --build build/hello_source_file
ctest \
  --test-dir build/hello_source_file \
  --output-on-failure
```

[CMakeLists.txt](CMakeLists.txt) links `gentest::gentest_main`, so the example
needs no `main()` of its own. The cases are
`hello_source_file/addition` and `hello_source_file/greeting`.

When the definitions can live in the header, the
[first example](../00_hello/) is simpler. For the rules on
where cases live, see [Writing tests](../../docs/writing_tests.md).
