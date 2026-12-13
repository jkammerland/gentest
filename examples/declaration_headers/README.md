# Scan declarations separately from test bodies

Edit a test body in [parse.cpp](parse.cpp) or [print.cpp](print.cpp)
without rerunning code generation. The generator scans [parse.hpp](parse.hpp)
and [print.hpp](print.hpp). Only the implementation files need the assertion
API and `<charconv>`.

## Build and run

Start at the repository root with [gentest installed](../README.md).
Replace `/opt/gentest` with your install prefix.

```bash
cmake -S examples/declaration_headers \
  -B build/examples/declaration_headers \
  -G Ninja \
  -DCMAKE_PREFIX_PATH=/opt/gentest \
  -DGENTEST_CODEGEN_JOBS=2
cmake --build build/examples/declaration_headers \
  --parallel 4
ctest --test-dir build/examples/declaration_headers \
  --output-on-failure
```

Expect `decimal/reads_prefix` and `decimal/writes_sign` to pass.
To add a case, declare it in a scanned header and define it in the
corresponding source. The next build updates the registrations.

`GENTEST_CODEGEN_JOBS=2` lets one generator process scan the two headers
concurrently. CMake defaults to one worker per process. `--parallel 4`
limits concurrent build jobs, several of which can run generators.
Choose a small worker count when building many targets together.

## Keep precompiled headers private

The [CMake project](CMakeLists.txt) puts both `.cpp` files in the
`test_bodies` object library. The executable links those objects and
registers tests with `gentest_attach_codegen(decimal_tests SOURCES parse.hpp print.hpp)`.

If many test bodies include `gentest/test.h`, try precompiling it for
`test_bodies`. This keeps the precompiled header (PCH) off the registration
sources. Keep the explicit includes so the files also build without a PCH.

```bash
cmake -S examples/declaration_headers \
  -B build/examples/declaration_headers \
  -DDECLARATION_HEADERS_PCH=ON
cmake --build build/examples/declaration_headers \
  --parallel 4
ctest --test-dir build/examples/declaration_headers \
  --output-on-failure
```

Building the PCH has a cost. Compare clean builds and typical edits in
your own suite. For a single target without a PCH, see
[Scan just the declarations](../../docs/writing_tests.md#scan-just-the-declarations).
