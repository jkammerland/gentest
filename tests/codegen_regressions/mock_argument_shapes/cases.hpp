#pragma once

#include "gentest/attributes.h"

namespace fixture {

[[using gentest: test("mock_argument_shapes/incomparable_parameters")]]
void incomparable_parameters();

[[using gentest: test("mock_argument_shapes/with_owns_text")]]
void with_owns_text();

[[using gentest: test("mock_argument_shapes/with_converts_values")]]
void with_converts_values();

[[using gentest: test("mock_argument_shapes/with_uses_own_text_comparison")]]
void with_uses_own_text_comparison();

[[using gentest: test("mock_argument_shapes/with_uses_own_pointer_comparison")]]
void with_uses_own_pointer_comparison();

[[using gentest: test("mock_argument_shapes/with_borrows_owned_pointers")]]
void with_borrows_owned_pointers();

[[using gentest: test("mock_argument_shapes/with_keeps_representable_values")]]
void with_keeps_representable_values();

[[using gentest: test("mock_argument_shapes/owned_pointer_mismatch_death"), death]]
void owned_pointer_mismatch_death();

[[using gentest: test("mock_argument_shapes/unrepresentable_values_death"), death]]
void unrepresentable_values_death();

[[using gentest: test("mock_argument_shapes/text_mismatch_death"), death]]
void text_mismatch_death();

} // namespace fixture
