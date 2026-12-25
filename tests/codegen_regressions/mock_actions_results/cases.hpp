#pragma once

#include "gentest/attributes.h"

namespace fixture {

[[using gentest: test("mock_actions_results/non_default_constructible_result")]]
void non_default_constructible_result();

[[using gentest: test("mock_actions_results/move_only_result")]]
void move_only_result();

[[gentest::test]]
void reference_action();

[[gentest::test]]
void move_only_container();

[[using gentest: test("mock_actions_results/stateful_action")]]
void stateful_action();

[[using gentest: test("mock_actions_results/out_parameters")]]
void out_parameters();

[[using gentest: test("mock_actions_results/owning_arguments")]]
void owning_arguments();

[[using gentest: test("mock_actions_results/borrowed_text_results")]]
void borrowed_text_results();

[[using gentest: test("mock_actions_results/independent_text_results")]]
void independent_text_results();

[[using gentest: test("mock_actions_results/results_use_the_callers_text")]]
void results_use_the_callers_text();

[[using gentest: test("mock_actions_results/member_pointer_actions")]]
void member_pointer_actions();

[[using gentest: test("mock_actions_results/reference_without_action_death"), death]]
void reference_without_action_death();

[[using gentest: test("mock_actions_results/unexpected_reference_call_death"), death]]
void unexpected_reference_call_death();

[[using gentest: test("mock_actions_results/unexpected_value_call_death"), death]]
void unexpected_value_call_death();

} // namespace fixture
