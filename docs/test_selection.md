# Test selection

Run one failing input by name, or select a group by pattern or tag. These
commands use the [metadata example](../examples/metadata/). From the repository
root, with gentest installed and visible to CMake, build it and list its cases.

```bash
cmake \
  -S examples/metadata \
  -B build/metadata \
  -G Ninja
cmake --build build/metadata
cd build/metadata
./gentest_metadata --list-tests
```

```text
metadata/bounded_value(-1)
metadata/bounded_value(11)
metadata/plain
```

## Run one input

Copy the name from the listing. Quote it so the shell passes parentheses,
spaces and other punctuation through unchanged.

```bash
./gentest_metadata --run='metadata/bounded_value(-1)'
```

A full name wins. Otherwise `--run` accepts a unique, case-sensitive suffix
of the requested kind. For example, `--run=plain` works here. A suffix can
start in the middle of a word. Use the full name if several cases match.

## Previewing a selection

To see which inputs will run, add `--list-selected` to the command.
For example, select both boundary values and leave out the negative one.

```bash
./gentest_metadata \
  --filter='metadata/bounded_value(*)' \
  --exclude='*(-1)' \
  --list-selected
```

```text
metadata/bounded_value(11)
```

Remove `--list-selected` to run the selection. The preview follows
[`--list` order](test_inventory.md) before shuffling and includes cases
marked `skip`. It runs no fixtures and writes no reports.

Patterns match the whole name, including the suite. `*` matches any number
of characters, including `/`. `?` matches one character. All other characters
are literal and case-sensitive. If you also pass `--run`, it takes precedence
over `--filter`.

## Select by tag

```bash
./gentest_metadata --list-tags
./gentest_metadata --tag=fast
```

The [case declarations](../examples/metadata/cases.hpp) give both boundary
values the tag `fast`. The untagged case stays out of this run.
Tags match whole labels, ignoring ASCII case. A comma is literal.
Repeat `--tag` to accept **any** of several tags.

## How the options combine

For a CI job that should run at least one fast test, use a positive selection
and remove any cases that belong in a slower job.

```bash
./gentest_metadata \
  --kind=test \
  --tag=fast \
  --exclude-tag=slow \
  --fail-on-empty
```

Name, kind and tag constraints must all match. Any matching `--exclude` or
`--exclude-tag` wins, even over `--run`. Repeat either exclusion to remove
more cases. With only exclusions, untagged cases remain eligible.

[Death tests](death_tests.md) are excluded by default. A direct `--run` of
one requires `--include-death`, which runs it in the current process. Use
the supervisor to check the death test's result.

## Selection errors

An empty selection usually succeeds. A preview prints nothing and a run
executes zero cases. Add `--fail-on-empty` to make both commands fail.
A selected case that skips still counts.

| Problem | What to check |
| --- | --- |
| `--run` finds no case | Check spelling and case with `--list-tests`. A missing name exits with code 3. |
| A suffix is ambiguous or the kind is wrong | Copy the full name and check `--kind`. |
| A benchmark or jitter filter fails | Check `--list-benches`. With `--kind=bench` or `--kind=jitter`, a name filter that matches no case of that kind is an error. Tags and exclusions can still produce an ordinary empty selection. |

See [exit codes](command_line.md#exit-codes) for scripts,
[runner workflows](runner_workflows.md) for debugging and replay, and
[CTest integration](discover_tests.md) for selecting registered entries.
