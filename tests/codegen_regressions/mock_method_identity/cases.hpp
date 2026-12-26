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

[[using gentest: test("mock_method_identity/unique_cast_base_death"), death]]
void unique_cast_base_death();

[[using gentest: test("mock_method_identity/constant_final_method_death"), death]]
void constant_final_method_death();

[[using gentest: test("mock_method_identity/noexcept_collision_death"), death]]
void noexcept_collision_death();

[[using gentest: test("mock_method_identity/null_member_death"), death]]
void null_member_death();

[[using gentest: test("mock_method_identity/assignment_death"), death]]
void assignment_death();

[[using gentest: test("mock_method_identity/runtime_foreign_static_death"), death]]
void runtime_foreign_static_death();

} // namespace fixture
