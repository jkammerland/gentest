# Extracted from tests/CMakeLists.txt to keep the top-level test list manageable.
# Regression binaries (manual runtime registration to isolate runner edge cases)
function(_gentest_add_measured_pair_no_substring_checks)
    set(one_value_args BENCH_NAME JITTER_NAME PROG RUN_PREFIX EXPECT_RC BENCH_SUBSTRING JITTER_SUBSTRING BENCH_EXTRA_FORBID JITTER_EXTRA_FORBID)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "" ${ARGN})

    foreach(_gentest_kind IN ITEMS bench jitter)
        if(_gentest_kind STREQUAL "bench")
            set(_gentest_name "${GENTEST_BENCH_NAME}")
            set(_gentest_expect "${GENTEST_BENCH_SUBSTRING}")
            set(_gentest_opposite "${GENTEST_JITTER_SUBSTRING}")
            set(_gentest_extra_forbid "${GENTEST_BENCH_EXTRA_FORBID}")
        else()
            set(_gentest_name "${GENTEST_JITTER_NAME}")
            set(_gentest_expect "${GENTEST_JITTER_SUBSTRING}")
            set(_gentest_opposite "${GENTEST_BENCH_SUBSTRING}")
            set(_gentest_extra_forbid "${GENTEST_JITTER_EXTRA_FORBID}")
        endif()

        set(_gentest_forbid "${_gentest_opposite}")
        if(NOT "${_gentest_extra_forbid}" STREQUAL "")
            if(NOT "${_gentest_forbid}" STREQUAL "")
                string(APPEND _gentest_forbid "|")
            endif()
            string(APPEND _gentest_forbid "${_gentest_extra_forbid}")
        endif()

        gentest_add_cmake_script_test(
            NAME ${_gentest_name}
            PROG ${GENTEST_PROG}
            SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
            ARGS --run=${GENTEST_RUN_PREFIX}/${_gentest_kind} --kind=${_gentest_kind}
            DEFINES
                "EXPECT_RC=${GENTEST_EXPECT_RC}"
                "REQUIRED_SUBSTRING=${_gentest_expect}"
                "FORBID_SUBSTRINGS=${_gentest_forbid}")
    endforeach()
endfunction()

function(_gentest_add_shared_fixture_blocked_reason_regression)
    set(one_value_args NAME_PREFIX PROG RUN REQUIRED_SUBSTRING)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "" ${ARGN})

    gentest_add_check_counts(
        NAME ${GENTEST_NAME_PREFIX}_blocked
        PROG ${GENTEST_PROG}
        PASS 0
        FAIL 0
        SKIP 0
        BLOCKED 1
        EXPECT_RC 1
        ARGS --run=${GENTEST_RUN} --kind=test)

    gentest_add_check_death(
        NAME ${GENTEST_NAME_PREFIX}_reports_reason
        PROG ${GENTEST_PROG}
        REQUIRED_SUBSTRING ${GENTEST_REQUIRED_SUBSTRING}
        ARGS --run=${GENTEST_RUN} --kind=test)
endfunction()

set(_gentest_manual_regressions
    "gentest_regression_bench_assert|bench_assert_propagation.cpp"
    "gentest_regression_shared_fixture_reentry|shared_fixture_reentry.cpp"
    "gentest_regression_shared_fixture_teardown_exit|shared_fixture_teardown_exit.cpp"
    "gentest_regression_member_shared_fixture_setup_skip|member_shared_fixture_setup_skip.cpp"
    "gentest_regression_member_shared_fixture_setup_skip_bench_jitter|member_shared_fixture_setup_skip_bench_jitter.cpp"
    "gentest_regression_shared_fixture_duplicate_registration|shared_fixture_duplicate_registration.cpp"
    "gentest_regression_shared_fixture_duplicate_registration_idempotent|shared_fixture_duplicate_registration_idempotent.cpp"
    "gentest_regression_shared_fixture_scope_conflict|shared_fixture_scope_conflict.cpp"
    "gentest_regression_shared_fixture_ordering|shared_fixture_ordering.cpp"
    "gentest_regression_fixture_group_shuffle_invariants|fixture_group_shuffle_invariants.cpp"
    "gentest_regression_shared_fixture_manual_create_throw_skip|shared_fixture_manual_create_throw_skip.cpp"
    "gentest_regression_shared_fixture_manual_create_skip|shared_fixture_manual_create_skip.cpp"
    "gentest_regression_shared_fixture_manual_create_assert_skip|shared_fixture_manual_create_assert_skip.cpp"
    "gentest_regression_shared_fixture_manual_create_expect_skip|shared_fixture_manual_create_expect_skip.cpp"
    "gentest_regression_shared_fixture_manual_create_expect_skip_precedence|shared_fixture_manual_create_expect_skip_precedence.cpp"
    "gentest_regression_shared_fixture_manual_create_expect_throw|shared_fixture_manual_create_expect_throw.cpp"
    "gentest_regression_shared_fixture_manual_create_stale_bench_error|shared_fixture_manual_create_stale_bench_error.cpp"
    "gentest_regression_shared_fixture_manual_setup_assert_skip|shared_fixture_manual_setup_assert_skip.cpp"
    "gentest_regression_shared_fixture_manual_setup_expect_skip_precedence|shared_fixture_manual_setup_expect_skip_precedence.cpp"
    "gentest_regression_shared_fixture_manual_setup_expect_throw|shared_fixture_manual_setup_expect_throw.cpp"
    "gentest_regression_shared_fixture_manual_setup_skip|shared_fixture_manual_setup_skip.cpp"
    "gentest_regression_shared_fixture_manual_setup_throw_skip|shared_fixture_manual_setup_throw_skip.cpp"
    "gentest_regression_shared_fixture_missing_factory_skip|shared_fixture_missing_factory_skip.cpp"
    "gentest_regression_shared_fixture_runtime_registration_during_run|shared_fixture_runtime_registration_during_run.cpp"
    "gentest_regression_shared_fixture_retry_after_failure|shared_fixture_retry_after_failure.cpp"
    "gentest_regression_runtime_case_snapshot_isolated|runtime_case_snapshot_isolated.cpp"
    "gentest_regression_logging_output|logging_output_regressions.cpp"
    "gentest_regression_runner_workflow|runner_workflow.cpp"
    "gentest_regression_shared_fixture_runtime_reentry_rejected|shared_fixture_runtime_reentry_rejected.cpp"
    "gentest_regression_shared_fixture_suite_scope_descendant|shared_fixture_suite_scope_descendant.cpp"
    "gentest_regression_shared_fixture_suite_scope_most_specific|shared_fixture_suite_scope_most_specific.cpp"
    "gentest_regression_shared_fixture_global_scope_prefix_collision|shared_fixture_global_scope_prefix_collision.cpp"
    "gentest_regression_shared_fixture_global_scope_most_specific|shared_fixture_global_scope_most_specific.cpp"
    "gentest_regression_shared_fixture_suite_scope_prefix_collision|shared_fixture_suite_scope_prefix_collision.cpp"
    "gentest_regression_shared_fixture_manual_teardown_throw_exit|shared_fixture_manual_teardown_throw_exit.cpp"
    "gentest_regression_shared_fixture_manual_teardown_assert_exit|shared_fixture_manual_teardown_assert_exit.cpp"
    "gentest_regression_shared_fixture_manual_teardown_expect_throw_exit|shared_fixture_manual_teardown_expect_throw_exit.cpp"
    "gentest_regression_shared_fixture_manual_teardown_skip_exit|shared_fixture_manual_teardown_skip_exit.cpp"
    "gentest_regression_cli_suffix_ambiguity|cli_suffix_ambiguity.cpp"
    "gentest_regression_orchestrator_fail_fast_blocks_measured|orchestrator_fail_fast_blocks_measured.cpp"
    "gentest_regression_orchestrator_fail_fast_blocks_measured_after_blocked|orchestrator_fail_fast_blocks_measured_after_blocked.cpp"
    "gentest_regression_measured_local_fixture_partial_setup_teardown|measured_local_fixture_partial_setup_teardown.cpp"
    "gentest_regression_measured_local_fixture_setup_assert_teardown_armed|measured_local_fixture_setup_assert_teardown_armed.cpp"
    "gentest_regression_measured_local_fixture_setup_expect_throw|measured_local_fixture_setup_expect_throw.cpp"
    "gentest_regression_measured_local_fixture_setup_throw_teardown_armed|measured_local_fixture_setup_throw_teardown_armed.cpp"
    "gentest_regression_measured_local_fixture_call_teardown_dualfail|measured_local_fixture_call_teardown_dualfail.cpp"
    "gentest_regression_measured_local_fixture_setup_skip_teardown_fail|measured_local_fixture_setup_skip_teardown_fail.cpp"
    "gentest_regression_measured_local_fixture_setup_skip_teardown_skip|measured_local_fixture_setup_skip_teardown_skip.cpp"
    "gentest_regression_measured_local_fixture_setup_failure_then_skip|measured_local_fixture_setup_failure_then_skip.cpp"
    "gentest_regression_measured_local_fixture_teardown_skip|measured_local_fixture_teardown_skip.cpp"
    "gentest_regression_time_unit_scaling|time_unit_scaling.cpp"
    "gentest_regression_runtime_reporting|runtime_reporting_regressions.cpp"
    "gentest_regression_runtime_selection|runtime_selection_regressions.cpp"
    "gentest_regression_async_blocking_timer_starvation|async_blocking_timer_starvation.cpp"
    "gentest_regression_async_stale_waiter|async_stale_waiter.cpp"
    "gentest_regression_async_waiter_token_growth|async_waiter_token_growth.cpp"
    "gentest_regression_async_completion|async_completion.cpp"
    "gentest_regression_async_composition|async_composition.cpp"
    "gentest_regression_async_adopted_ready_queue|async_adopted_ready_queue.cpp"
    "gentest_regression_reporting_attachment_collision|reporting_attachment_collision.cpp")

foreach(_gentest_manual_regression IN LISTS _gentest_manual_regressions)
    string(REPLACE "|" ";" _gentest_manual_regression_fields "${_gentest_manual_regression}")
    list(GET _gentest_manual_regression_fields 0 _gentest_manual_target)
    list(GET _gentest_manual_regression_fields 1 _gentest_manual_source)

    gentest_add_manual_regression(
        TARGET ${_gentest_manual_target}
        SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/${_gentest_manual_source})
endforeach()
unset(_gentest_manual_regressions)
unset(_gentest_manual_regression)
unset(_gentest_manual_regression_fields)
unset(_gentest_manual_target)
unset(_gentest_manual_source)

# Keep the full 202,000-wait space-bound stress test practical under QEMU.
# Optimize only this driver; retain assertions and the runtime's configured flags.
if(MSVC)
    # Native MSVC Debug enables /RTC1, which is incompatible with /O2.
    target_compile_options(gentest_regression_async_waiter_token_growth PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/O2>")
else()
    target_compile_options(gentest_regression_async_waiter_token_growth PRIVATE -O2)
endif()

gentest_add_python_program_test(NAME runner_workflow_contract
    PROG gentest_regression_runner_workflow
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_runner_workflow.py)
set_tests_properties(runner_workflow_contract PROPERTIES LABELS "public-api;runner")

gentest_add_suite(regression_output_capture
    TARGET gentest_regression_output_capture
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/output_capture.cpp
    OUTPUT_DIR regressions/output_capture
    NO_CTEST)
gentest_add_python_program_test(NAME regression_output_capture
    PROG gentest_regression_output_capture
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_output_capture.py)

gentest_add_suite(regression_local_fixture_teardown
    TARGET gentest_regression_local_fixture_teardown
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/local_fixture_teardown_on_throw.cpp
    OUTPUT_DIR regressions/local_fixture_teardown
    NO_CTEST)

gentest_add_suite(regression_cleanup_outcomes
    TARGET gentest_regression_cleanup_outcomes
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/cleanup_outcomes.cpp
    OUTPUT_DIR regressions/cleanup_outcomes
    NO_CTEST)
gentest_add_python_program_test(NAME regression_cleanup_outcomes
    PROG gentest_regression_cleanup_outcomes
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cleanup_outcomes.py)

gentest_add_suite(regression_temporary_directory
    TARGET gentest_regression_temporary_directory
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/temporary_directory.cpp
    OUTPUT_DIR regressions/temporary_directory
    NO_CTEST)
gentest_add_python_program_test(NAME regression_temporary_directory
    PROG gentest_regression_temporary_directory
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_temporary_directory.py)

gentest_add_suite(regression_parameter_row_ids
    TARGET gentest_regression_parameter_row_ids
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/parameter_row_ids.cpp
    OUTPUT_DIR regressions/parameter_row_ids
    NO_CTEST)
gentest_discover_tests(gentest_regression_parameter_row_ids TEST_FILTER "row_ids/matrix*" FAIL_ON_EMPTY)
gentest_add_python_program_test(NAME regression_parameter_row_ids
    PROG gentest_regression_parameter_row_ids
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_parameter_row_ids.py
    ARGS "${CMAKE_CTEST_COMMAND}" "${CMAKE_BINARY_DIR}" "$<CONFIG>")

gentest_add_suite(regression_local_fixture_teardown_noexceptions
    TARGET gentest_regression_local_fixture_teardown_noexceptions
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/local_fixture_teardown_noexceptions.cpp
    OUTPUT_DIR regressions/local_fixture_teardown_noexceptions
    NO_CTEST)
gentest_add_suite(regression_async_local_fixture_teardown_noexceptions
    TARGET gentest_regression_async_local_fixture_teardown_noexceptions
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/async_local_fixture_teardown_noexceptions.cpp
    OUTPUT_DIR regressions/async_local_fixture_teardown_noexceptions
    NO_CTEST)
target_compile_options(gentest_regression_local_fixture_teardown_noexceptions
    PRIVATE
        $<$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>:/EHs-c->
        $<$<NOT:$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>>:-fno-exceptions>)
target_compile_definitions(gentest_regression_local_fixture_teardown_noexceptions
    PRIVATE
        FMT_USE_EXCEPTIONS=0
        FMT_EXCEPTIONS=0
        _HAS_EXCEPTIONS=0)
gentest_add_python_program_test(NAME regression_temporary_directory_noexceptions
    PROG gentest_regression_local_fixture_teardown_noexceptions
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_temporary_directory.py
    ARGS noexceptions)
target_compile_options(gentest_regression_async_local_fixture_teardown_noexceptions
    PRIVATE
        $<$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>:/EHs-c->
        $<$<NOT:$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>>:-fno-exceptions>)
target_compile_definitions(gentest_regression_async_local_fixture_teardown_noexceptions
    PRIVATE
        FMT_USE_EXCEPTIONS=0
        FMT_EXCEPTIONS=0
        _HAS_EXCEPTIONS=0)
add_library(gentest_regression_throw_with_exceptions STATIC ${CMAKE_CURRENT_SOURCE_DIR}/regressions/throw_with_exceptions.cpp)
target_compile_features(gentest_regression_throw_with_exceptions PRIVATE cxx_std_20)
target_include_directories(gentest_regression_throw_with_exceptions PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(gentest_regression_async_local_fixture_teardown_noexceptions PRIVATE gentest_regression_throw_with_exceptions)
gentest_link_mocks(gentest_regression_async_local_fixture_teardown_noexceptions PRIVATE gentest_header_suite_mocks)

gentest_add_suite(regression_shared_fixture_setup_skip
    TARGET gentest_regression_shared_fixture_setup_skip
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/shared_fixture_setup_skip.cpp
    OUTPUT_DIR regressions/shared_fixture_setup_skip
    NO_CTEST)

gentest_add_suite(regression_shared_fixture_setup_failure_noexceptions
    TARGET gentest_regression_shared_fixture_setup_failure_noexceptions
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/shared_fixture_setup_failure_noexceptions.cpp
    OUTPUT_DIR regressions/shared_fixture_setup_failure_noexceptions
    NO_CTEST)
target_compile_options(gentest_regression_shared_fixture_setup_failure_noexceptions
    PRIVATE
        $<$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>:/EHs-c->
        $<$<NOT:$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>>:-fno-exceptions>)
target_compile_definitions(gentest_regression_shared_fixture_setup_failure_noexceptions
    PRIVATE
        FMT_USE_EXCEPTIONS=0
        FMT_EXCEPTIONS=0
        _HAS_EXCEPTIONS=0)

gentest_add_suite(regression_shared_fixture_setup_skip_bench_jitter
    TARGET gentest_regression_shared_fixture_setup_skip_bench_jitter
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/shared_fixture_setup_skip_bench_jitter.cpp
    OUTPUT_DIR regressions/shared_fixture_setup_skip_bench_jitter
    NO_CTEST)

gentest_add_suite(regression_shared_fixture_manual_free_blocked
    TARGET gentest_regression_shared_fixture_manual_free_blocked
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/shared_fixture_manual_free_blocked.cpp
    OUTPUT_DIR regressions/shared_fixture_manual_free_blocked
    NO_CTEST)

gentest_add_suite(regression_measured_generated_local_fixture_partial_setup_teardown
    TARGET gentest_regression_mg_lf_partial_teardown
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_generated_local_fixture_partial_setup_teardown.cpp
    OUTPUT_DIR regressions/mg_lf_partial_teardown
    NO_CTEST)

gentest_add_suite(regression_measured_generated_local_fixture_setup_throw_teardown_armed
    TARGET gentest_regression_mg_lf_setup_throw_teardown
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_generated_local_fixture_setup_throw_teardown_armed.cpp
    OUTPUT_DIR regressions/mg_lf_setup_throw_teardown
    NO_CTEST)

gentest_add_suite(regression_measured_generated_local_fixture_partial_setup_teardown_noexceptions
    TARGET gentest_regression_mg_lf_partial_teardown_noexc
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_generated_local_fixture_partial_setup_teardown.cpp
    OUTPUT_DIR regressions/mg_lf_partial_teardown_noexc
    NO_CTEST)

gentest_add_suite(regression_measured_generated_local_fixture_setup_throw_teardown_armed_noexceptions
    TARGET gentest_regression_mg_lf_setup_throw_teardown_noexc
    CASES ${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_generated_local_fixture_setup_throw_teardown_armed.cpp
    OUTPUT_DIR regressions/mg_lf_setup_throw_teardown_noexc
    NO_CTEST)

foreach(_gentest_noexc_target
        gentest_regression_mg_lf_partial_teardown_noexc
        gentest_regression_mg_lf_setup_throw_teardown_noexc)
    target_compile_options(${_gentest_noexc_target}
        PRIVATE
            $<$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>:/EHs-c->
            $<$<NOT:$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>>:-fno-exceptions>)
    target_compile_definitions(${_gentest_noexc_target}
        PRIVATE
            FMT_USE_EXCEPTIONS=0
            FMT_EXCEPTIONS=0
            _HAS_EXCEPTIONS=0
            GENTEST_EXPECT_NO_EXCEPTIONS=1)
endforeach()

gentest_add_cmake_script_test(
    NAME regression_artifact_manifest_schema_matches_validator_contract
    NO_EMULATOR
    PROG ${CMAKE_COMMAND}
    SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckArtifactManifestSchemaContract.cmake"
    DEFINES
        "SCHEMA=${PROJECT_SOURCE_DIR}/docs/schemas/gentest.artifact_manifest.v1.schema.json")

# Check a manifest that this build wrote, not only the schema text.
get_target_property(_gentest_schema_manifest gentest_integration_tests GENTEST_CODEGEN_OUTPUTS)
list(FILTER _gentest_schema_manifest INCLUDE REGEX "\\.artifact_manifest\\.json$")
add_test(NAME regression_artifact_manifest_schema_accepts_codegen_output
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_artifact_manifest_schema.py"
        "${PROJECT_SOURCE_DIR}/docs/schemas/gentest.artifact_manifest.v1.schema.json" "${_gentest_schema_manifest}")
unset(_gentest_schema_manifest)

gentest_add_cmake_script_test(
    NAME regression_mock_manifest_schema_matches_serializer_contract
    NO_EMULATOR
    PROG ${CMAKE_COMMAND}
    SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckMockManifestSchemaContract.cmake"
    DEFINES
        "SCHEMA=${PROJECT_SOURCE_DIR}/docs/schemas/gentest.mock_manifest.v1.schema.json")

gentest_add_cmake_script_test(
    NAME regression_check_death_required_substrings_literal_semicolon
    NO_EMULATOR
    PROG ${CMAKE_COMMAND}
    SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckDeathLiteralSemicolonRegression.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/regression_check_death_required_substrings_literal_semicolon"
        "GENTEST_TESTS_MODULE=${PROJECT_SOURCE_DIR}/cmake/GentestTests.cmake"
        "GENERATOR=${CMAKE_GENERATOR}"
        "GENERATOR_PLATFORM=${CMAKE_GENERATOR_PLATFORM}"
        "GENERATOR_TOOLSET=${CMAKE_GENERATOR_TOOLSET}"
        "MAKE_PROGRAM=${CMAKE_MAKE_PROGRAM}"
        "BUILD_CONFIG=$<CONFIG>")

gentest_add_cmake_script_test(
    NAME regression_module_artifact_manifest_asserts_exact_generated_paths
    NO_EMULATOR
    PROG ${CMAKE_COMMAND}
    SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckModuleArtifactManifestAssertionExactPaths.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/regression_module_artifact_manifest_asserts_exact_generated_paths"
        "MODULE_ASSERTIONS=${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/ModuleArtifactManifestAssertions.cmake")

gentest_add_cmake_script_test(
    NAME regression_llvm_config_probe_ignores_unsupported_unversioned
    NO_EMULATOR
    PROG ${CMAKE_COMMAND}
    SCRIPT "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckLlvmConfigMinimumProbe.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/regression_llvm_config_probe_ignores_unsupported_unversioned"
        "SHIMS_MODULE=${PROJECT_SOURCE_DIR}/cmake/GentestLlvmDependencyShims.cmake")

gentest_add_check_death(
    NAME regression_bench_assert_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "benchmark call failed for regressions/bench_assert_should_fail"
    ARGS --run=regressions/bench_assert_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_bench_assert_failure_reports_reason
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "intentional benchmark assertion failure"
    ARGS --run=regressions/bench_assert_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_jitter_assert_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "jitter call failed for regressions/jitter_assert_should_fail"
    ARGS --run=regressions/jitter_assert_should_fail --kind=jitter)

gentest_add_check_death(
    NAME regression_jitter_assert_failure_reports_reason
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "intentional jitter assertion failure"
    ARGS --run=regressions/jitter_assert_should_fail --kind=jitter)

gentest_add_check_death(
    NAME regression_bench_fatal_assert_failure_reports_detail
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "intentional fatal benchmark assertion failure"
    ARGS --run=regressions/bench_fatal_assert_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_bench_fatal_assert_failure_reports_location
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "failed at tests/regressions/bench_assert_propagation.cpp:"
    ARGS --run=regressions/bench_fatal_assert_should_fail --kind=bench)

gentest_add_run_and_check_file(
    NAME regression_bench_fatal_assert_failure_junit_reports_detail
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_fatal_assert_failure_detail.xml
    REQUIRED_SUBSTRING "intentional fatal benchmark assertion failure"
    EXPECT_RC 1
    ARGS --run=regressions/bench_fatal_assert_should_fail --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_fatal_assert_failure_detail.xml)

gentest_add_run_and_check_file(
    NAME regression_bench_fatal_assert_failure_junit_reports_location
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_fatal_assert_failure_location.xml
    REQUIRED_SUBSTRING "tests/regressions/bench_assert_propagation.cpp:"
    EXPECT_RC 1
    ARGS --run=regressions/bench_fatal_assert_should_fail --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_fatal_assert_failure_location.xml)

gentest_add_check_death(
    NAME regression_bench_std_exception_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "benchmark call failed for regressions/bench_std_exception_should_fail"
    ARGS --run=regressions/bench_std_exception_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_bench_fail_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "benchmark call failed for regressions/bench_fail_should_fail"
    ARGS --run=regressions/bench_fail_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_bench_skip_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "benchmark call failed for regressions/bench_skip_should_fail"
    ARGS --run=regressions/bench_skip_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_jitter_std_exception_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "jitter call failed for regressions/jitter_std_exception_should_fail"
    ARGS --run=regressions/jitter_std_exception_should_fail --kind=jitter)

gentest_add_check_death(
    NAME regression_jitter_fail_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "jitter call failed for regressions/jitter_fail_should_fail"
    ARGS --run=regressions/jitter_fail_should_fail --kind=jitter)

gentest_add_check_death(
    NAME regression_jitter_fatal_assert_failure_reports_detail
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "intentional fatal jitter assertion failure"
    ARGS --run=regressions/jitter_fatal_assert_should_fail --kind=jitter)

gentest_add_check_death(
    NAME regression_jitter_fatal_assert_failure_reports_location
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "failed at tests/regressions/bench_assert_propagation.cpp:"
    ARGS --run=regressions/jitter_fatal_assert_should_fail --kind=jitter)

gentest_add_run_and_check_file(
    NAME regression_jitter_fatal_assert_failure_junit_reports_detail
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_fatal_assert_failure_detail.xml
    REQUIRED_SUBSTRING "intentional fatal jitter assertion failure"
    EXPECT_RC 1
    ARGS --run=regressions/jitter_fatal_assert_should_fail --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_fatal_assert_failure_detail.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_fatal_assert_failure_junit_reports_location
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_fatal_assert_failure_location.xml
    REQUIRED_SUBSTRING "tests/regressions/bench_assert_propagation.cpp:"
    EXPECT_RC 1
    ARGS --run=regressions/jitter_fatal_assert_should_fail --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_fatal_assert_failure_location.xml)

gentest_add_check_death(
    NAME regression_jitter_skip_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "jitter call failed for regressions/jitter_skip_should_fail"
    ARGS --run=regressions/jitter_skip_should_fail --kind=jitter)

gentest_add_run_and_check_file(
    NAME regression_runtime_reporting_fallback_assertion_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/runtime_reporting_fallback_assertion.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/runtime_reporting/fallback_assertion_failure --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/runtime_reporting_fallback_assertion.xml)

gentest_add_cmake_script_test(
    NAME regression_runtime_reporting_github_annotation_escapes_file_title
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/runtime_reporting/gha,title:punct --kind=test --github-annotations
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=::error file=C%3A/repo%2Cwin/src/runtime_reporting_case.cpp,line=77,title=regressions/runtime_reporting/gha%2Ctitle%3Apunct::"
        "FORBID_SUBSTRING=::error file=C:/repo,win/src/runtime_reporting_case.cpp,line=77,title=regressions/runtime_reporting/gha,title:punct::")

gentest_add_cmake_script_test(
    NAME regression_runtime_reporting_junit_cdata_token_split
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRuntimeReportingCdata.cmake"
    ARGS --run=regressions/runtime_reporting/junit_cdata_close_token_failure --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/runtime_reporting_cdata_token.xml
    DEFINES
        "JUNIT_FILE=${CMAKE_CURRENT_BINARY_DIR}/runtime_reporting_cdata_token.xml"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_runtime_reporting_junit_xml_control_sanitized
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRuntimeReportingXmlSanitize.cmake"
    ARGS --run=regressions/runtime_reporting/junit_invalid_xml_control_failure --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/runtime_reporting_xml_control.xml
    DEFINES
        "JUNIT_FILE=${CMAKE_CURRENT_BINARY_DIR}/runtime_reporting_xml_control.xml"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_runtime_reporting_junit_open_failure_is_visible
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/runtime_reporting/pass_for_junit_io_visibility --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=failed to open JUnit report:"
        "EXPECT_COUNT_SUBSTRING=failed to open JUnit report:"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME regression_runtime_selection_mixed_summary_counts
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --filter=regressions/runtime_selection/mixed_summary_*
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=Summary: passed 2/2")

gentest_add_cmake_script_test(
    NAME regression_runtime_selection_duplicate_name_summary_first_location
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=regressions/runtime_selection/duplicate_name --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=runtime_selection_regressions.cpp:17")

gentest_add_cmake_script_test(
    NAME regression_runtime_selection_duplicate_name_summary_second_location
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=regressions/runtime_selection/duplicate_name --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=runtime_selection_regressions.cpp:20")

gentest_add_check_contains(
    NAME regression_runtime_selection_list_death
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    REQUIRED_SUBSTRING regressions/runtime_selection/death_case
    ARGS --list-death)

gentest_add_check_death(
    NAME regression_runtime_selection_exact_death_requires_opt_in
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    REQUIRED_SUBSTRING "Case 'regressions/runtime_selection/death_case' is a death test; rerun with --include-death"
    ARGS --run=regressions/runtime_selection/death_case --kind=test)

gentest_add_check_counts(
    NAME regression_runtime_selection_exact_death_opt_in
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/runtime_selection/death_case --kind=test --include-death)

gentest_add_cmake_script_test(
    NAME regression_runtime_selection_positive_bench_table
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/runtime_selection/bench_table_case
        --kind=bench
        --bench-table
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=regressions/runtime_selection/bench_table_case")

gentest_add_cmake_script_test(
    NAME regression_logging_output_default_sink_visible_on_pass
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/default_sink_visible_on_pass --kind=test
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=default sink visible on pass"
        "EXPECT_COUNT_SUBSTRING=default sink visible on pass"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME regression_logging_output_default_sink_visible_on_sync_fail
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/default_sink_visible_on_sync_fail --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=default sink visible on sync fail"
        "EXPECT_COUNT_SUBSTRING=default sink visible on sync fail"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME regression_logging_output_custom_sink_receives_logs
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/custom_sink_receives_logs --kind=test
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=Summary: passed 1/1; failed 0; skipped 0; blocked 0; xfail 0; xpass 0.")

gentest_add_cmake_script_test(
    NAME regression_logging_output_remove_all_sinks_silences_default
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/remove_all_sinks_silences_default --kind=test
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=Summary: passed 1/1; failed 0; skipped 0; blocked 0; xfail 0; xpass 0."
        "FORBID_SUBSTRING=removed sinks hidden on pass")

gentest_add_cmake_script_test(
    NAME regression_logging_output_handle_destruction_does_not_remove_sink
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/handle_destruction_does_not_remove_sink --kind=test
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=Summary: passed 1/1; failed 0; skipped 0; blocked 0; xfail 0; xpass 0.")

gentest_add_cmake_script_test(
    NAME regression_logging_output_explicit_remove_before_reassigning_handle
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/explicit_remove_before_reassigning_handle --kind=test
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=Summary: passed 1/1; failed 0; skipped 0; blocked 0; xfail 0; xpass 0.")

gentest_add_cmake_script_test(
    NAME regression_logging_output_async_default_sink_visible_on_fail
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/async_default_sink_visible_on_fail --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=default sink visible on async fail"
        "EXPECT_COUNT_SUBSTRING=default sink visible on async fail"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME regression_logging_output_async_default_sink_visible_on_pass
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/async_default_sink_visible_on_pass --kind=test --no-color
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=default sink visible on async pass"
        "EXPECT_COUNT_SUBSTRING=default sink visible on async pass"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME regression_logging_output_adopted_thread_log_visible
    PROG $<TARGET_FILE:gentest_regression_logging_output>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/logging_output/adopted_thread_log_visible --kind=test --no-color
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=default sink visible from adopted thread"
        "EXPECT_COUNT_SUBSTRING=default sink visible from adopted thread"
        "EXPECT_COUNT=1")

gentest_add_check_death(
    NAME regression_logging_output_unadopted_thread_log_death
    PROG gentest_regression_logging_output
    REQUIRED_SUBSTRINGS
        "gentest: fatal: log called without an active test context."
        "Did you forget to set the current context in this thread/coroutine?"
    ARGS --run=regressions/logging_output/unadopted_thread_log_crashes --kind=test)

if(WIN32 AND GENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS)
    set_tests_properties(regression_logging_output_unadopted_thread_log_death PROPERTIES DISABLED "$<CONFIG:Debug>")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/MeasuredRegressions.cmake")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_reentry_no_timeout
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_reentry>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    ARGS --run=regressions/shared_fixture_reentry_smoke --kind=test
    DEFINES TIMEOUT_SEC=10 EXPECT_RC=0)

gentest_add_check_death(
    NAME regression_shared_fixture_teardown_failure_exits_nonzero
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_teardown_exit>
    REQUIRED_SUBSTRING "intentional shared fixture teardown failure"
    ARGS --run=regressions/shared_fixture_teardown_failure_exit --kind=test)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_teardown_failure_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_teardown_exit>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_teardown_failure_reports_failure.xml
    REQUIRED_SUBSTRING "errors=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_teardown_failure_exit --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_teardown_failure_reports_failure.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_teardown_failure_junit_preserves_case_count
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_teardown_exit>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_teardown_failure_preserves_case_count.xml
    REQUIRED_SUBSTRING "tests=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_teardown_failure_exit --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_teardown_failure_preserves_case_count.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_teardown_failure_junit_reports_detail
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_teardown_exit>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_teardown_failure_reports_detail.xml
    REQUIRED_SUBSTRING "fixture teardown failed for regressions::TeardownFailureFixture: intentional shared fixture teardown failure"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_teardown_failure_exit --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_teardown_failure_reports_detail.xml)

gentest_add_check_death(
    NAME regression_shared_fixture_teardown_failure_summary_failed_count
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_teardown_exit>
    REQUIRED_SUBSTRING "Summary: passed 1/1; failed 1; skipped 0; blocked 0; xfail 0; xpass 0."
    ARGS --run=regressions/shared_fixture_teardown_failure_exit --kind=test)

gentest_add_check_counts(
    NAME regression_local_fixture_teardown_unwind
    PROG $<TARGET_FILE:gentest_regression_local_fixture_teardown>
    PASS 0
    FAIL 1
    SKIP 2)

gentest_add_check_death(
    NAME regression_local_fixture_teardown_noexceptions_fatal_assert_runs_teardown
    PROG $<TARGET_FILE:gentest_regression_local_fixture_teardown_noexceptions>
    REQUIRED_SUBSTRING "local-fixture-teardown-noexc-marker"
    ARGS --run=regressions/local_fixture_teardown_noexceptions/fatal_assert)

gentest_add_check_death(
    NAME regression_local_fixture_teardown_noexceptions_fatal_assert_termination_message
    PROG $<TARGET_FILE:gentest_regression_local_fixture_teardown_noexceptions>
    REQUIRED_SUBSTRING "terminating after fatal assertion"
    ARGS --run=regressions/local_fixture_teardown_noexceptions/fatal_assert)

gentest_add_check_death(
    NAME regression_async_local_fixture_teardown_noexceptions_fatal_assert_runs_teardown
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    REQUIRED_SUBSTRING "async-local-fixture-teardown-noexc-marker"
    ARGS --run=regressions/async_local_fixture_teardown_noexceptions/fatal_assert)

gentest_add_check_death(
    NAME regression_async_local_fixture_teardown_noexceptions_fatal_assert_termination_message
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    REQUIRED_SUBSTRING "terminating after fatal assertion"
    ARGS --run=regressions/async_local_fixture_teardown_noexceptions/fatal_assert)

gentest_add_cmake_script_test(
    NAME regression_async_local_fixture_teardown_noexceptions_interleaved_uses_current_teardown
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*regressions/async_local_fixture_teardown_noexceptions/interleaved/* --kind=test
    DEFINES
        "EXPECT_RC=NONZERO"
        "REQUIRED_SUBSTRINGS=async-local-fixture-teardown-noexc-first-marker|terminating after fatal assertion"
        "FORBID_SUBSTRING=async-local-fixture-teardown-noexc-second-marker")

gentest_add_cmake_script_test(
    NAME regression_async_local_fixture_teardown_noexceptions_context_without_hook_ignores_stale_tls
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*regressions/async_local_fixture_teardown_noexceptions/plain_interleaved/* --kind=test
    DEFINES
        "EXPECT_RC=NONZERO"
        "REQUIRED_SUBSTRING=terminating after fatal assertion"
        "FORBID_SUBSTRING=async-local-fixture-teardown-noexc-second-marker")

gentest_add_cmake_script_test(
    NAME regression_async_noexceptions_skip_reports_reason
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*async_local_fixture_teardown_noexceptions/skip/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRINGS=Summary: passed 0/9; failed 0; skipped 9|skip reason before suspension|skip reason after a yield|skip reason after a timer|skip reason from a child coroutine that is too long to store inline|skip reason after a finished child|skip reason from a joined child that is too long to store inline|skip reason from a foreign coroutine that is too long to store inline|skip reason from an async local setUp|skip reason from a synchronous local setUp"
        "FORBID_SUBSTRING=unknown exception")

gentest_add_cmake_script_test(
    NAME regression_async_noexceptions_skip_runs_local_teardown
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*async_local_fixture_teardown_noexceptions/skip/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=async-noexc-caller-local-destroyed"
        "EXPECT_COUNT_SUBSTRING=async-local-fixture-teardown-noexc-marker"
        "EXPECT_COUNT=7")

# The mocks are destroyed after the skip has left the coroutine, when no exception is unwinding.
gentest_add_cmake_script_test(
    NAME regression_async_noexceptions_skip_ignores_missing_mock_calls
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*async_local_fixture_teardown_noexceptions/skip_with_mock/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRINGS=Summary: passed 0/2; failed 0; skipped 2|skip reason from a child of a coroutine that holds a mock|skip reason from a body whose fixture holds a mock"
        "FORBID_SUBSTRING=expected 1 call(s)")

gentest_add_cmake_script_test(
    NAME regression_async_noexceptions_escaping_exceptions_are_reported
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*async_local_fixture_teardown_noexceptions/escape/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=Summary: passed 0/3; failed 3|unexpected std::exception: exception from code built with exceptions|unknown exception|unexpected std::exception: exception from a foreign coroutine built with exceptions"
        "EXPECT_COUNT_SUBSTRING=async-local-fixture-teardown-noexc-marker"
        "EXPECT_COUNT=3")

gentest_add_cmake_script_test(
    NAME regression_async_noexceptions_shared_setup_skip_reports_reason
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*async_local_fixture_teardown_noexceptions/shared_skip/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=blocked 1|fixture setup failed: skip reason from an async shared setUp"
        "FORBID_SUBSTRING=unknown exception")

gentest_add_cmake_script_test(
    NAME regression_async_noexceptions_shared_setup_skip_ignores_missing_mock_calls
    PROG $<TARGET_FILE:gentest_regression_async_local_fixture_teardown_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=*async_local_fixture_teardown_noexceptions/shared_skip_with_mock/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=blocked 1|fixture setup failed: skip reason from a shared setUp that holds a mock"
        "FORBID_SUBSTRING=expected 1 call(s)")

gentest_add_cmake_script_test(
    NAME regression_async_completion_values_and_runner_delivery
    PROG $<TARGET_FILE:gentest_regression_async_completion>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --no-color
    DEFINES "TIMEOUT_SEC=30" "EXPECT_RC=0" "REQUIRED_SUBSTRING=Summary: passed 2/2")
set_tests_properties(regression_async_completion_values_and_runner_delivery PROPERTIES TIMEOUT 30)

gentest_add_cmake_script_test(
    NAME regression_async_composition_ordinary_awaitables_and_join
    PROG $<TARGET_FILE:gentest_regression_async_composition>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    DEFINES TIMEOUT_SEC=10 EXPECT_RC=0)

gentest_add_cmake_script_test(
    NAME regression_async_stale_waiter_tokens_ignore_canceled_posts
    PROG $<TARGET_FILE:gentest_regression_async_stale_waiter>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    DEFINES TIMEOUT_SEC=10 EXPECT_RC=0)

gentest_add_cmake_script_test(
    NAME regression_async_waiter_tokens_stay_bounded
    PROG $<TARGET_FILE:gentest_regression_async_waiter_token_growth>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    DEFINES TIMEOUT_SEC=30 EXPECT_RC=0)

gentest_add_cmake_script_test(
    NAME regression_async_blocking_timer_starvation_times_out_yielding_child
    PROG $<TARGET_FILE:gentest_regression_async_blocking_timer_starvation>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    DEFINES TIMEOUT_SEC=5 EXPECT_RC=0)

if(NOT CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
    gentest_add_cmake_script_test(
        NAME regression_async_stop_token_overloads_require_exceptions
        NO_EMULATOR
        PROG ${CMAKE_COMMAND}
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncStopTokenNoExceptions.cmake"
        DEFINES
            "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/async_stop_token_no_exceptions"
            "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "CXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "CXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
            "CXX_COMPILER_ARG1=${CMAKE_CXX_COMPILER_ARG1}"
            "CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}"
            "CXX_SYSROOT=${CMAKE_SYSROOT}"
            "CXX_FLAGS=${CMAKE_CXX_FLAGS}")

    gentest_add_cmake_script_test(
        NAME regression_async_discarded_awaitable_is_diagnosed
        NO_EMULATOR
        PROG ${CMAKE_COMMAND}
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncDiscardedAwaitable.cmake"
        DEFINES
            "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/async_discarded_awaitable"
            "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "CXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "CXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
            "CXX_COMPILER_ARG1=${CMAKE_CXX_COMPILER_ARG1}"
            "CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}"
            "CXX_SYSROOT=${CMAKE_SYSROOT}"
            "CXX_FLAGS=${CMAKE_CXX_FLAGS}")
endif()

gentest_add_cmake_script_test(
    NAME regression_async_adopted_ready_queue_completion_no_deadlock
    PROG $<TARGET_FILE:gentest_regression_async_adopted_ready_queue>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=regressions/async_adopted_ready_queue/* --kind=test --no-color
    DEFINES
        TIMEOUT_SEC=5
        EXPECT_RC=0
        "REQUIRED_SUBSTRINGS=Summary: passed 2/2|adopted worker released after owner completion")

gentest_add_cmake_script_test(
    NAME regression_async_adopted_stop_token_condition_variable_any
    PROG $<TARGET_FILE:gentest_regression_async_adopted_ready_queue>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    ARGS --run=regressions/async_adopted_stop_token/00_condition_variable_any --kind=test --no-color
    DEFINES
        TIMEOUT_SEC=5
        EXPECT_RC=0
        "REQUIRED_SUBSTRING=condition_variable_any worker observed context stop")

gentest_add_cmake_script_test(
    NAME regression_async_adopted_stop_token_condition_variable
    PROG $<TARGET_FILE:gentest_regression_async_adopted_ready_queue>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    ARGS --run=regressions/async_adopted_stop_token/01_condition_variable --kind=test --no-color
    DEFINES
        TIMEOUT_SEC=5
        EXPECT_RC=0
        "REQUIRED_SUBSTRING=condition_variable worker observed context stop")

gentest_add_cmake_script_test(
    NAME regression_async_adopted_stop_token_callback_can_log
    PROG $<TARGET_FILE:gentest_regression_async_adopted_ready_queue>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    ARGS --run=regressions/async_adopted_stop_token/02_stop_callback_can_log --kind=test --no-color
    DEFINES
        TIMEOUT_SEC=5
        EXPECT_RC=0
        "REQUIRED_SUBSTRING=stop callback observed leased gentest context")

if(WIN32 AND GENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS)
    set_tests_properties(
        regression_local_fixture_teardown_noexceptions_fatal_assert_runs_teardown
        regression_temporary_directory_noexceptions
        regression_local_fixture_teardown_noexceptions_fatal_assert_termination_message
        regression_async_local_fixture_teardown_noexceptions_fatal_assert_runs_teardown
        regression_async_local_fixture_teardown_noexceptions_fatal_assert_termination_message
        regression_async_local_fixture_teardown_noexceptions_interleaved_uses_current_teardown
        regression_async_local_fixture_teardown_noexceptions_context_without_hook_ignores_stale_tls
        PROPERTIES DISABLED "$<CONFIG:Debug>")
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/SharedFixtures.cmake")
