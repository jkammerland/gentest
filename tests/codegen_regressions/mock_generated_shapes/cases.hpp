#pragma once

#include "gentest/attributes.h"

namespace fixture {

[[using gentest: test("mock_generated_shapes/parameter_names")]]
void parameter_names();

[[using gentest: test("mock_generated_shapes/parameter_packs")]]
void parameter_packs();

[[using gentest: test("mock_generated_shapes/operator_templates")]]
void operator_templates();

[[using gentest: test("mock_generated_shapes/qualified_expressions")]]
void qualified_expressions();

[[using gentest: test("mock_generated_shapes/top_level_parameter_qualifiers")]]
void top_level_parameter_qualifiers();

[[using gentest: test("mock_generated_shapes/va_list_parameters")]]
void va_list_parameters();

[[using gentest: test("mock_generated_shapes/default_arguments")]]
void default_arguments();

[[using gentest: test("mock_generated_shapes/unnamed_parameters")]]
void unnamed_parameters();

[[using gentest: test("mock_generated_shapes/constrained_templates")]]
void constrained_templates();

[[using gentest: test("mock_generated_shapes/default_template_arguments")]]
void default_template_arguments();

[[using gentest: test("mock_generated_shapes/dependent_return_types")]]
void dependent_return_types();

[[using gentest: test("mock_generated_shapes/class_template_members")]]
void class_template_members();

[[using gentest: test("mock_generated_shapes/private_types_in_signatures")]]
void private_types_in_signatures();

[[using gentest: test("mock_generated_shapes/inherited_constructors")]]
void inherited_constructors();

[[using gentest: test("mock_generated_shapes/unusable_inherited_constructors")]]
void unusable_inherited_constructors();

[[using gentest: test("mock_generated_shapes/constructors_of_standard_bases")]]
void constructors_of_standard_bases();

[[using gentest: test("mock_generated_shapes/names_of_generated_members")]]
void names_of_generated_members();

[[using gentest: test("mock_generated_shapes/template_argument_values")]]
void template_argument_values();

} // namespace fixture
