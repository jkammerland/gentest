#pragma once

#include "gentest/attributes.h"

namespace fixture {

[[using gentest: test("mock_method_identity/multiple_inheritance_signatures")]]
void multiple_inheritance_signatures();

[[using gentest: test("mock_method_identity/multiple_inheritance_same_signature")]]
void multiple_inheritance_same_signature();

[[using gentest: test("mock_method_identity/inherited_methods")]]
void inherited_methods();

[[using gentest: test("mock_method_identity/foreign_signature_death"), death]]
void foreign_signature_death();

[[using gentest: test("mock_method_identity/hidden_overloads")]]
void hidden_overloads();

[[using gentest: test("mock_method_identity/shared_overrides")]]
void shared_overrides();

[[using gentest: test("mock_method_identity/inherited_non_virtual_death"), death]]
void inherited_non_virtual_death();

[[using gentest: test("mock_method_identity/cast_base_death"), death]]
void cast_base_death();

[[using gentest: test("mock_method_identity/final_method_death"), death]]
void final_method_death();

[[using gentest: test("mock_method_identity/foreign_static_death"), death]]
void foreign_static_death();

[[using gentest: test("mock_method_identity/noexcept_template_death"), death]]
void noexcept_template_death();

} // namespace fixture
