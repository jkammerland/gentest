#pragma once

[[using gentest: test, typo_in_declaration]]
void out_of_line_case();

[[using gentest: test, typo_in_definition]]
inline void inline_case() {}

#define ANNOTATED [[using gentest: test, typo_in_macro]]

inline void not_a_case() {}

ANNOTATED inline void macro_case() {}
