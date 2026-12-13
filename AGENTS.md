# Working on gentest

See [CONTRIBUTING.md](CONTRIBUTING.md) for builds, lint, coverage and platform setup.

## Changes

- Follow nearby code and `.clang-format`. Use the repository's [LLVM toolchain](CONTRIBUTING.md#repository-llvm-toolchain).
- Put public APIs in `include/gentest/`, runtime code in `src/` and code generation in `tools/src/`. Edit the generator, never its output.
- Write free-function tests in headers. Use parameters for fixtures. For [module registration](docs/modules.md), export cases and fixture types.
- Cover regressions and edge cases. Update affected counts and inventories in `tests/`. Diagnose failures before changing assertions.
- Run focused checks first. Run CTest and relevant repository checks before pushing. Use `RelWithDebInfo` on Windows. Report any gaps.
- Keep commits scoped and use [Conventional Commits](CONTRIBUTING.md#commits-and-pull-requests).

## Documentation

- Lead with code. Follow one working example from setup to use. Introduce terms as needed.
- Preserve information density. Cut redundant prose and keep useful examples and searchable terms.
- Teach one concept per example. Omit unrelated tags, custom names and flags.
- Give runnable commands in fenced blocks, one option per line for long commands. Comment only on non-obvious choices.
- Explain consequences the reader cannot infer. Omit narration, copied diagnostics and implementation history.
- Keep one explanation per topic and link to it. Keep measurements in the PR and instructions in the guide.
- Read the edited sections in order. Check examples, links and incoming anchors.
