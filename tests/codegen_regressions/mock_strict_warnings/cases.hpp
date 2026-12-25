#pragma once

#include "gentest/attributes.h"

namespace fixture {

[[using gentest: test("mock_strict_warnings/deprecated_methods")]]
void deprecated_methods();

[[using gentest: test("mock_strict_warnings/unavailable_methods")]]
void unavailable_methods();

[[using gentest: test("mock_strict_warnings/non_virtual_destructor")]]
void non_virtual_destructor();

} // namespace fixture
