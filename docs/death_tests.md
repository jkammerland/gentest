# Death tests

A parser may deliberately abort on invalid input. Mark that check with
`death` so [CTest](discover_tests.md#death-tests) runs it in a separate
process and the rest of the suite can continue.

```cpp
#include <cstdio>
#include <cstdlib>

namespace parser {

inline void check_length(int length) {
    if (length < 0) {
        std::fputs("negative length\n", stderr);
        std::abort();
    }
}

[[using gentest: test, death]]
inline void rejects_negative_length() {
    check_length(-1);
}

} // namespace parser
```

## Run a death test

Add the case to [a test executable](writing_tests.md#a-first-test-file).
Use `gentest_supervise` to check that the body aborts, crashes or exits
with a nonzero status. Require the diagnostic to distinguish the intended
abort from an unrelated crash.

```bash
gentest_supervise \
  --case parser/rejects_negative_length \
  --expect "negative length" \
  --timeout-ms 5000 \
  --inactivity-ms 1000 \
  -- ./my_tests
```

`--expect` checks stdout and stderr. A timeout, a normal assertion failure
or a crash outside the body fails the test. The supervisor then prints the
child's output. After a timeout or watchdog failure, it prints the last
64 KiB. A skip returns 77.

Progress renews the one-second inactivity deadline. The five-second limit still applies.
See [reporting progress and quiet periods](notifications.md#report-progress-from-a-case).

## Run through the build system

With CMake, `gentest_discover_tests(my_tests)` registers the example as
`death/parser/rejects_negative_length`. Run the group from the build directory.

```bash
ctest \
  -R '^death/' \
  --output-on-failure
```

See [CTest options](discover_tests.md#death-tests) to require a diagnostic
or set deadlines. For [Bazel](buildsystems/bazel.md#death-tests),
[Meson](buildsystems/meson.md#death-tests) or
[Xmake](buildsystems/xmake.md#death-tests), register the full case name
with the build system.

## Debug the child directly

List runnable death tests, then start the child under a debugger.
Type `run` in GDB. The selected case can terminate that process.

```bash
./my_tests --list-death
gdb --args ./my_tests \
  --include-death \
  --run=parser/rejects_negative_length
```

If the process died but the test failed, check **where** it died.
The body starts after argument factories and implicit conversions.
A crash during fixture setup, argument evaluation or teardown fails the case.

- Pass values with nontrivial moves or destructors by reference, for example
  `void rejects_input(const Input &input = make_input())`.
- If generated code cannot access or bind a default expression, supply an
  explicit value with `parameters(...)` or a template argument with
  `template(T, Type)`. A non-template wrapper can handle dependent types.
- In a [build without exceptions](assertions.md), a failed fatal assertion
  calls `std::terminate()`. To check this path, expect
  `terminating after fatal assertion`.

## Keep cleanup outside the child

Every supervised case starts with fresh fixtures, including suite and
global fixtures. In-memory changes disappear when the child exits, but
files and database writes can survive. Arrange their cleanup in the parent
because an abrupt exit can skip teardown and destructors.
