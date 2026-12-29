# Xmake project

[xmake.lua](xmake.lua) creates a mock library and two suites with the helper from
[a gentest installation](../../docs/install/linux.md).

```bash
cd examples/xmake
export GENTEST_PREFIX=/opt/gentest
xmake f -P . -m debug
xmake build -P .
xmake test -P .
```

`-P .` selects this project. Without it, Xmake uses the `xmake.lua` at the root of
the gentest checkout. In a project of your own, leave it out.

Pass [runner options](../../docs/command_line.md) to select one test:

```bash
xmake run -P . checkout_tests --run=checkout/charges_the_total
```

[Xmake guide](../../docs/buildsystems/xmake.md) · [Mocks](../../docs/mock_generation.md)
