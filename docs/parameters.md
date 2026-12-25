# Parameters and templates

| What varies? | Use |
|---|---|
| Independent inputs | [`parameters`](#value-parameters) for every combination |
| Inputs paired with expected results | [`parameter_rows`](#rows-instead-of-combinations) for specific rows |
| Numeric bounds or sample counts | [Generated ranges](#generated-number-ranges) |
| Types or compile-time values | [`template`](#templates) |

## Value parameters

To check a string at several lengths with different fill characters,
give each parameter a list of values. gentest runs every combination.

```cpp
#pragma once

#include "gentest/test.h"

#include <string>

namespace params {

[[using gentest: parameters(size, 1, 3), parameters(fill, 'a', 'b')]]
inline void repeat(int size, char fill) {
    const std::string text(size, fill);
    gentest::expect_eq(text.size(), static_cast<std::size_t>(size));
    gentest::expect_eq(text.back(), fill);
}

} // namespace params
```

Two lengths and two characters produce four cases. Values appear in
function parameter order. Quote the full name when running one combination.

```bash
./my_tests --filter='params/repeat(*'
./my_tests --run="params/repeat(1, 'a')"
```

### Rows instead of combinations

When each input has one expected result, pair them with `parameter_rows`.
The first tuple names the parameters. Each following tuple supplies one row.

```cpp
#pragma once

#include "gentest/test.h"

#include <string_view>

namespace params {

[[using gentest: parameter_rows((input, expected), ("", 0), ("abc", 3))]]
inline void length(std::string_view input, int expected) {
    gentest::expect_eq(input.size(), static_cast<std::size_t>(expected));
}

} // namespace params
```

This generates two cases. If another parameter has its own list of values,
gentest runs each row once for every value in that list.

### Name parameter rows

Give each row an ID to keep the case name stable when its values change.
Add a string before the values in every row.

```cpp
#pragma once

#include "gentest/test.h"

#include <string_view>

namespace params {

[[using gentest: parameter_rows((input, accepted),
    ("empty input", "", false), ("decimal", "42", true))]]
inline void accepts(std::string_view input, bool accepted) {
    gentest::expect_eq(!input.empty(), accepted);
}

} // namespace params
```

```bash
./my_tests --run='params/accepts[empty input]'
```

The runner, CTest and JUnit use the same name. Template arguments come
first, then each `[ID]` in attribute order, then the remaining values in
parentheses, including those from unnamed rows.

Use unique, nonblank UTF-8 string literals without control characters.
Names encode `[`, `]`, `%`, `;`, `/` and `\` as `%5B`, `%5D`, `%25`,
`%3B`, `%2F` and `%5C`. Copy the full name from `--list`.

### How values are written

Codegen pastes each value into the generated call as a C++ expression, so the
value of a non-string parameter can be a literal, a constant or an expression
such as `std::chrono::milliseconds{10}` or `Point{1, 2}`. Names resolve as they would
inside the case's namespace. The case name shows the expression that codegen
passes, not its computed value: `parameters(limit, kLimit)` gives a name ending
in `(kLimit)`.

Macros appear by name too, and your compiler expands them. The attribute list
can come from a macro itself:

```cpp
#pragma once

#include "gentest/test.h"

#include <climits>

#define LIMIT_TEST(name, limit)                                  \
    [[using gentest: test, parameters(value, 0, INT_MAX, limit)]] \
    inline void name(int value)

namespace limits {

LIMIT_TEST(is_not_negative, SCHAR_MAX) {
    gentest::expect(value >= 0);
}

} // namespace limits
```

```text
limits/is_not_negative(0)
limits/is_not_negative(INT_MAX)
limits/is_not_negative(SCHAR_MAX)
```

In a list from a macro, codegen writes the expansion instead of the name when
the macro stands for several values, takes a parameter of the surrounding macro,
or is undefined or redefined later in the header. The same goes for a macro that
expands to one of these. If a later header of the same source redefines the
macro, the test gets the later value.

Commas inside brackets, literals and template arguments belong to the value.
Without name lookup, codegen can't always tell `a < b, c > (d)` from a template,
so put comparisons in parentheses: `parameters(ok, (a < b), (c > d))`.

String and character parameters are quoted for you:

- For a string parameter (`std::string`, `std::string_view`, `const char*` and
  their wide and UTF variants), codegen turns every value that isn't a string
  literal into one. `parameters(s, hello, "world")` passes `"hello"` and
  `"world"`, and `parameters(s, kName)` passes the text `"kName"`, not the
  constant's value. If a macro writes the list, a macro in it that stands for a
  string literal passes that literal. Codegen adds the `L`, `u8`, `u` or `U`
  prefix the parameter type needs, to raw literals too.
- For a character parameter, a single character becomes a character literal.
  `parameters(c, a, 'z')` passes `'a'` and `'z'`.

Codegen recognizes a string parameter by how its type is spelled. Any type
whose name contains `string` counts, so for a `std::optional<std::string>`
parameter `parameters(o, std::nullopt)` passes the text `"std::nullopt"`. A type
alias such as `using Name = std::string;` doesn't count. For every other
parameter, codegen removes the quotes around a quoted value: for a
`std::filesystem::path` parameter, write `std::filesystem::path("data.txt")`,
not `"data.txt"`.

### Generated number ranges

Use these attributes to generate numeric values for a parameter.

| Attribute | Values | Example |
|---|---|---|
| `range(name, start, step, end)` | `start`, `start + step`, ... up to and including `end` | `range(i, 1, 2, 9)`: 1, 3, 5, 7, 9 |
| `range(name, "start:step:end")` | The same, written as one string | `range(i, "1:2:9")`: 1, 3, 5, 7, 9 |
| `linspace(name, start, end, count)` | `count` evenly spaced values from `start` to `end` | `linspace(x, 0.0, 1.0, 5)`: 0, 0.25, 0.5, 0.75, 1 |
| `geom(name, start, factor, count)` | `count` values, each `factor` times the one before | `geom(n, 1, 2, 5)`: 1, 2, 4, 8, 16 |
| `logspace(name, start, end, count)` or `logspace(name, start, end, count, base)` | `count` powers of `base` (10 by default), with exponents evenly spaced from `start` to `end` | `logspace(f, -3, 3, 7)`: 0.001, 0.01, ... 1000 |

`geomspace` and `geospace` are other names for `geom`.

Codegen computes these values while it generates code, so:

- The bounds, step, factor, count and base must be numeric literals. Decimal,
  hexadecimal, binary and octal integers, floating-point literals with
  exponents, suffixes and digit separators all work. A named constant or an
  expression is an error.
- The parameter must have an integer or floating-point type. For an integer
  parameter, `linspace`, `geom` and `logspace` round each value to the nearest
  integer. `geom` and `logspace` calculate with `double` when the factor, base
  or an exponent is not a whole number, so such values are exact only up to
  2^53.
- `linspace` ends at exactly `end`, and so does a floating-point `range` when
  a step lands within rounding error of it.
- A step of 0 counts as 1, and a count below 1 counts as 1. A step that moves
  away from `end` is an error. Each parameter can have at most 1,000,000 values.
- Floating-point values appear in names with up to 17 significant digits, so
  `logspace(f, -3, 3, 7)` includes a case ending in `(0.10000000000000001)`.

### Mix values with fixtures

List each parameter in only one attribute. Supply one value per
name in each row. A parameter without generated values keeps its default
argument or, if it has none, receives a [fixture](fixtures.md).

If you bind a later parameter, supply earlier defaulted arguments too.
For overloaded cases supply every defaulted argument. Give annotated
function templates distinct C++ names to avoid overload ambiguity.

## Templates

`template(NAME, arguments...)` lists the arguments for one template parameter.
It works for type, value and template template parameters:

```cpp
#pragma once

#include "gentest/test.h"

#include <deque>
#include <vector>

namespace parameterized {

// Two element types x two container templates produce four concrete cases.
template <typename T, template <class...> class Container>
[[using gentest: template(T, int, long), template(Container, std::vector, std::deque)]]
void push_pop() {
    Container<T> values;
    gentest::expect_true(values.empty());
    values.push_back(T{7});
    gentest::expect_eq(values.back(), T{7});
    values.pop_back();
    gentest::expect_true(values.empty());
}

} // namespace parameterized
```

```text
parameterized/push_pop<int,std::deque>
parameterized/push_pop<int,std::vector>
parameterized/push_pop<long,std::deque>
parameterized/push_pop<long,std::vector>
```

Provide a `template(...)` attribute for every template parameter.
You can omit them all if each parameter has a default, is a pack or
can be deduced from the generated call.

Each template combination runs with every set of value parameters.
For example, `template(T, int, long)` and `parameters(v, 2, 4)` generate
four cases, including `typed_values<int>(2)`. See the
[parameterized project](../examples/parameterized) for a complete example.

### Strings as template arguments

A type with a constructor for string literals can be a template parameter.
Pass it the literal:

```cpp
#pragma once

#include "gentest/test.h"

#include <cstddef>
#include <string_view>

namespace formats {

template <std::size_t N> struct FixedString {
    char text[N]{};

    consteval FixedString(const char (&literal)[N]) {
        for (std::size_t i = 0; i < N; ++i) {
            text[i] = literal[i];
        }
    }
};

template <FixedString Pattern>
[[using gentest: template(Pattern, "%d", "%s")]]
void has_placeholder() {
    gentest::expect(std::string_view{Pattern.text}.starts_with('%'));
}

} // namespace formats
```

For every other template parameter, codegen removes the quotes around an
argument, so `template(T, "std::pair<int, int>")` binds the type.

### Template parameter packs

For a template parameter pack, write each set of arguments as a parenthesized
row in the same `template(...)` attribute; `()` is the empty pack:

```cpp
#pragma once

#include "gentest/test.h"

#include <list>
#include <tuple>
#include <vector>

namespace packs {

template <template <class...> class... Cs>
[[using gentest: template(Cs, (), (std::vector), (std::vector, std::list))]]
void tt_pack() {
    using tuple_t    = std::tuple<Cs<int>...>;
    const auto arity = std::tuple_size_v<tuple_t>;
    gentest::expect_eq(arity, sizeof...(Cs), "template-template pack arity");
}

} // namespace packs
```

This expands to three cases: `packs/tt_pack<>`, `packs/tt_pack<std::vector>`
and `packs/tt_pack<std::vector,std::list>`.

A pack needs parenthesized rows, and a row can't have an empty entry. Quotes
around an entry work as they do for other template arguments. A type or
template template parameter that isn't a pack doesn't accept a parenthesized
row.

### Fixture types from template parameters

A fixture parameter's type can be a template type parameter that `template(...)`
binds. Each case then gets a fixture of the bound type, with that type's
lifetime:

```cpp
#pragma once

#include "gentest/test.h"

#include <vector>

namespace buffers {

struct SmallBuffer {
    std::vector<int> data = std::vector<int>(4);
};

struct LargeBuffer {
    std::vector<int> data = std::vector<int>(1024);
};

template <typename Buffer>
[[using gentest: template(Buffer, SmallBuffer, LargeBuffer)]]
void filled(Buffer &buffer) {
    gentest::expect(!buffer.data.empty());
}

} // namespace buffers
```

This declares `buffers/filled<LargeBuffer>` and `buffers/filled<SmallBuffer>`.
The fixture type must be exactly the template parameter, not a pack and not
declared after a pack, and each argument must name a class, enum or type alias.
Codegen rejects other fixture types that depend on a template parameter.
