# Bazel project

[BUILD.bazel](BUILD.bazel) creates a mock library and two `cc_test` suites.
[MODULE.bazel](MODULE.bazel) takes gentest from the checkout around this example.

Bazel builds the code generator on first use. Install Bazel 9, Clang, CMake and the
[LLVM and Clang development packages](../../docs/install/linux.md), and name the
Clang to use.

```bash
cd examples/bazel
export GENTEST_BAZEL_LOCAL_CLANG=/usr/lib/llvm-23/bin/clang++
bazel test //...
```

If the generator build can't find LLVM, also name its CMake packages.
[.bazelrc](.bazelrc) passes these variables on.

```bash
export LLVM_DIR=/usr/lib/llvm-23/lib/cmake/llvm
export Clang_DIR=/usr/lib/llvm-23/lib/cmake/clang
```

Pass [runner options](../../docs/command_line.md) to select one test:

```bash
bazel run //:checkout_tests -- --run=checkout/charges_the_total
```

On macOS and Windows, see the [Bazel guide](../../docs/buildsystems/bazel.md) for
the extra settings.
