#pragma once

[[using gentest: test("unit/case")]]
void unit_case();

#ifdef UNIT_EXTRA
[[using gentest: test("unit/extra")]]
void unit_extra();
#endif
