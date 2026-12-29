# Meson project

[meson.build](meson.build) describes a mock library and two suites, and gentest's
helper creates their targets.

Meson compiles gentest with your project. You supply `gentest_codegen`, the code
generator, from [an installation](../../docs/install/linux.md) of the same version.
Meson also has to find fmt. If only the gentest installation has it, first add
the `pkgconfig` folder of that installation to `PKG_CONFIG_PATH`.

```bash
cd examples/meson
meson setup build \
  -Dgentest:codegen_path=/opt/gentest/bin/gentest_codegen
meson compile -C build
meson test \
  -C build \
  --print-errorlogs
```

The first command downloads gentest as [gentest.wrap](subprojects/gentest.wrap)
says. In your own project, set its `revision` to the tag of your installation. To use a checkout that you already have, link it before that command. From
this directory, the checkout around the example is:

```bash
ln -s ../../.. subprojects/gentest
```

Pass [runner options](../../docs/command_line.md) to select one test:

```bash
meson test -C build checkout_tests --test-args="--run=checkout/charges_the_total"
```

[Meson guide](../../docs/buildsystems/meson.md) · [Mocks](../../docs/mock_generation.md)
