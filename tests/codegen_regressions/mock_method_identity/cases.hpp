#pragma once

#include "gentest/attributes.h"

namespace fixture {

[[using gentest: test("mock_method_identity/multiple_inheritance_signatures")]]
void multiple_inheritance_signatures();

[[using gentest: test("mock_method_identity/multiple_inheritance_same_signature")]]
void multiple_inheritance_same_signature();

[[using gentest: test("mock_method_identity/inherited_methods")]]
void inherited_methods();

[[using gentest: test("mock_method_identity/hidden_base_overloads")]]
void hidden_base_overloads();

[[using gentest: test("mock_method_identity/same_method_in_two_bases")]]
void same_method_in_two_bases();

[[using gentest: test("mock_method_identity/covariant_methods_in_two_bases")]]
void covariant_methods_in_two_bases();

[[using gentest: test("mock_method_identity/member_template_overload")]]
void member_template_overload();

[[using gentest: test("mock_method_identity/base_pointer_names_override")]]
void base_pointer_names_override();

[[using gentest: test("mock_method_identity/cast_without_noexcept")]]
void cast_without_noexcept();

[[using gentest: test("mock_method_identity/restricted_bases")]]
void restricted_bases();

[[using gentest: test("mock_method_identity/using_declared_overload")]]
void using_declared_overload();

[[using gentest: test("mock_method_identity/inherited_non_virtual_death"), death]]
void inherited_non_virtual_death();

[[using gentest: test("mock_method_identity/final_method_death"), death]]
void final_method_death();

[[using gentest: test("mock_method_identity/covariant_base_pointer_death"), death]]
void covariant_base_pointer_death();

[[using gentest: test("mock_method_identity/foreign_signature_death"), death]]
void foreign_signature_death();

} // namespace fixture
