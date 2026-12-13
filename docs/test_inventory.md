# Test inventory

Use the inventory to find a case's declaration, its owner or the requirements
it covers. From the [metadata example's build directory](test_selection.md),
inspect the cases without running them.

```bash
./gentest_metadata --list
```

```text
metadata/bounded_value(-1) [gentest:tags=fast;requires=LIMIT-001;owner=examples] (cases.hpp:13)
metadata/bounded_value(11) [gentest:tags=fast;requires=LIMIT-001;owner=examples] (cases.hpp:13)
metadata/plain (cases.hpp:21)
```

The first two entries point to the same [function](../examples/metadata/cases.hpp).
Each input gets its own case and inherits the function's metadata.

## Find cases for a requirement

Export the inventory as JSON. For example, use `jq` to print the owner and
case name for every input that covers `LIMIT-001`.

```bash
./gentest_metadata --list-json > inventory.json
jq -r '
  .[] | select(.requirements | index("LIMIT-001"))
  | [.owner, .name] | join(" ")
' inventory.json
```

```text
examples metadata/bounded_value(-1)
examples metadata/bounded_value(11)
```

The array includes every compiled case, even skipped and death cases, sorted
by name, file and line. Selection options do not change it. To see which
cases a command would run, [preview the selection](test_selection.md#previewing-a-selection).
For outcomes, join a [report](reports.md) to the inventory by case name.

## Fields

Every object contains these keys. Invalid UTF-8 bytes become U+FFFD.

| Key | JSON type | Meaning |
| --- | --- | --- |
| `name` | string | Full name for `--run` and reports. |
| `file`, `line` | string, number | Declaration location. Generated cases inside the project use paths relative to the top-level source directory. |
| `suite` | string | Suite containing the case. |
| `kind` | string | `test`, `bench` or `jitter`. |
| `is_death`, `async` | booleans | Whether the case is a [death test](death_tests.md) or a [coroutine](async.md), respectively. |
| `tags`, `requirements` | arrays of strings | Labels and requirement IDs declared on the case. |
| `owner` | string | Declared owner, or an empty string. |
| `skipped`, `skipReason` | boolean, string | [Static skip](assertions.md) and its reason, empty if absent. |
| `fixture`, `fixtureLifetime` | strings | Qualified fixture type, if any, and how the runner groups the case. |
| `baseline` | boolean | Whether the measured case is a baseline. |
| `itemsPerCall` | number | Logical items per measured call, default 1. |

## Identify shared fixtures

For a case with several shared [fixtures](fixtures.md), `fixture` names the
first in parameter order. A free function with only local parameters has an
empty `fixture` and a lifetime of `none`.

| `fixtureLifetime` | Meaning | [`gentest::FixtureLifetime`](runner_api.md) |
| --- | --- | --- |
| `none` | No shared fixture groups the case. | `None` |
| `suite` | Shares a suite fixture. | `MemberSuite` |
| `global` | Shares a global fixture. | `MemberGlobal` |
| `local` | A [deprecated member test](../DEPRECATIONS.md) gets a new class instance per case. | `MemberEphemeral` |
