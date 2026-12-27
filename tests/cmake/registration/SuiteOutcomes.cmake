# End-to-end behavioral checks with structured suite inventory
set(_gentest_suite_inventory_checks
    "unit|gentest_unit_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/unit.list"
    "integration|gentest_integration_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/integration.list"
    "skiponly|gentest_skiponly_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/skiponly.list"
    "fixtures|gentest_fixtures_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/fixtures.list"
    "readme_fixtures|gentest_readme_fixtures_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/readme_fixtures.list"
    "templates|gentest_templates_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/templates.list"
    "mocking|gentest_mocking_tests|${CMAKE_CURRENT_SOURCE_DIR}/expected/mocking.list")

foreach(_gentest_inventory IN LISTS _gentest_suite_inventory_checks)
    string(REPLACE "|" ";" _gentest_inventory_fields "${_gentest_inventory}")
    list(GET _gentest_inventory_fields 0 _gentest_inventory_name)
    list(GET _gentest_inventory_fields 1 _gentest_inventory_prog)
    list(GET _gentest_inventory_fields 2 _gentest_inventory_expected_list)

    gentest_add_check_inventory(
        NAME ${_gentest_inventory_name}_inventory
        PROG ${_gentest_inventory_prog}
        EXPECTED_LIST_FILE ${_gentest_inventory_expected_list})
endforeach()
unset(_gentest_suite_inventory_checks)
unset(_gentest_inventory)
unset(_gentest_inventory_fields)
unset(_gentest_inventory_name)
unset(_gentest_inventory_prog)
unset(_gentest_inventory_expected_list)

gentest_add_check_inventory(
    NAME unit_inventory_legacy_expected_list
    PROG gentest_unit_tests
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/unit_legacy_plain.list)

gentest_add_check_inventory(
    NAME outcomes_inventory_status_markers
    PROG gentest_outcomes_tests
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/outcomes_status.list)

gentest_add_check_inventory(
    NAME inventory_parser_semicolon_case_name
    PROG ${CMAKE_COMMAND}
    ARGS -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/FakeInventoryProgram.cmake --
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/fake_inventory_semicolon_status.list)

gentest_add_check_inventory(
    NAME inventory_parser_blocked_case_name
    PROG ${CMAKE_COMMAND}
    ARGS -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/FakeBlockedInventoryProgram.cmake --
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/fake_inventory_blocked_status.list)

gentest_add_check_counts(NAME failing_counts PROG $<TARGET_FILE:gentest_failing_tests> PASS 0 FAIL 15 SKIP 0 BLOCKED 2)

# The raw failing suite run is expected to fail
set_tests_properties(failing PROPERTIES WILL_FAIL TRUE)

# Verify argument-mismatch message content for mock expectations

gentest_add_check_death(
    NAME failing_free_fixture_alloc_message
    PROG $<TARGET_FILE:gentest_failing_tests>
    REQUIRED_SUBSTRING "fixture allocation failed for 'failing::NullFreeFixture': returned null"
    ARGS --run=failing/alloc/free_null)

gentest_add_check_death(
    NAME failing_suite_fixture_alloc_message
    PROG $<TARGET_FILE:gentest_failing_tests>
    REQUIRED_SUBSTRING "fixture 'failing::NullSuiteFixture' fixture allocation returned null"
    ARGS --run=failing/alloc/suite_null)

gentest_add_check_death(
    NAME failing_global_fixture_alloc_message
    PROG $<TARGET_FILE:gentest_failing_tests>
    REQUIRED_SUBSTRING "fixture 'failing::NullGlobalFixture' fixture allocation returned null"
    ARGS --run=failing/alloc/global_null)


# Runtime skip/xfail/XPASS outcome checks
set(_gentest_outcomes_runtime_checks
    "outcomes_runtime_skip_simple|0|0|1|0|0|outcomes/runtime_skip_simple"
    "outcomes_runtime_skip_if|0|0|1|0|0|outcomes/runtime_skip_if"
    "outcomes_runtime_skip_prefix_user_text|0|0|1|0|0|outcomes/runtime_skip_prefix_user_text"
    "outcomes_xfail_expect_fail|0|0|0|1|0|outcomes/xfail_expect_fail"
    "outcomes_xfail_after_failure|0|0|0|1|0|outcomes/xfail_after_failure"
    "outcomes_xfail_throw|0|0|0|1|0|outcomes/xfail_throw"
    "outcomes_xfail_xpass|0|0|0|0|1|outcomes/xfail_xpass"
    "outcomes_skip_overrides_xfail|0|0|1|0|0|outcomes/skip_overrides_xfail"
    "outcomes_skip_after_failure_is_fail|0|1|0|0|0|outcomes/skip_after_failure_is_fail")

foreach(_gentest_check IN LISTS _gentest_outcomes_runtime_checks)
    string(REPLACE "|" ";" _gentest_fields "${_gentest_check}")
    list(GET _gentest_fields 0 _gentest_name)
    list(GET _gentest_fields 1 _gentest_pass)
    list(GET _gentest_fields 2 _gentest_fail)
    list(GET _gentest_fields 3 _gentest_skip)
    list(GET _gentest_fields 4 _gentest_xfail)
    list(GET _gentest_fields 5 _gentest_xpass)
    list(GET _gentest_fields 6 _gentest_run)

    gentest_add_check_counts(
        NAME ${_gentest_name}
        PROG $<TARGET_FILE:${PROJECT_NAME}_outcomes_tests>
        PASS ${_gentest_pass}
        FAIL ${_gentest_fail}
        SKIP ${_gentest_skip}
        XFAIL ${_gentest_xfail}
        XPASS ${_gentest_xpass}
        ARGS --run=${_gentest_run})
endforeach()
unset(_gentest_outcomes_runtime_checks)
unset(_gentest_check)
unset(_gentest_fields)
unset(_gentest_name)
unset(_gentest_pass)
unset(_gentest_fail)
unset(_gentest_skip)
unset(_gentest_xfail)
unset(_gentest_xpass)
unset(_gentest_run)

gentest_add_run_and_check_file(
    NAME outcomes_junit_runtime_skip_prefix_user_text
    PROG $<TARGET_FILE:${PROJECT_NAME}_outcomes_tests>
    FILE ${CMAKE_BINARY_DIR}/outcomes_junit_runtime_skip_prefix.xml
    REQUIRED_SUBSTRING "failures=\"0\""
    ARGS --run=outcomes/runtime_skip_prefix_user_text --junit=${CMAKE_BINARY_DIR}/outcomes_junit_runtime_skip_prefix.xml)

gentest_add_run_and_check_file(
    NAME outcomes_junit_xfail_mapping
    PROG $<TARGET_FILE:${PROJECT_NAME}_outcomes_tests>
    FILE ${CMAKE_BINARY_DIR}/outcomes_junit_xfail.xml
    REQUIRED_SUBSTRING "message=\"xfail: expected failure\""
    ARGS --run=outcomes/xfail_expect_fail --junit=${CMAKE_BINARY_DIR}/outcomes_junit_xfail.xml)

gentest_add_run_and_check_file(
    NAME outcomes_junit_xpass_mapping
    PROG $<TARGET_FILE:${PROJECT_NAME}_outcomes_tests>
    FILE ${CMAKE_BINARY_DIR}/outcomes_junit_xpass.xml
    REQUIRED_SUBSTRING "xpass: unexpected pass"
    EXPECT_RC 1
    ARGS --run=outcomes/xfail_xpass --junit=${CMAKE_BINARY_DIR}/outcomes_junit_xpass.xml)

# libassert integration counts (optional)
if(GENTEST_WITH_LIBASSERT)
    # Link libassert into the generated test target (support either upstream target name)
    if(TARGET libassert-lib)
        target_link_libraries(${PROJECT_NAME}_libassert_tests PRIVATE libassert-lib)
    elseif(TARGET libassert::assert)
        target_link_libraries(${PROJECT_NAME}_libassert_tests PRIVATE libassert::assert)
    else()
        message(FATAL_ERROR "libassert not found: enable FetchContent or provide a libassert package")
    endif()

    gentest_add_check_counts(
        NAME libassert_counts
        PROG $<TARGET_FILE:${PROJECT_NAME}_libassert_tests>
        PASS 7
        FAIL 10
        SKIP 0)

    # The raw suite run is expected to fail due to failing tests
    set_tests_properties(libassert PROPERTIES WILL_FAIL TRUE)

    # Only the failure of an EXPECT itself lets the case continue.
    gentest_add_cmake_script_test(
        NAME libassert_assert_inside_expect_stops_case
        PROG $<TARGET_FILE:${PROJECT_NAME}_libassert_tests>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
        ARGS --run=libassert/assert_inside_expect_operand --no-color
        DEFINES
            "EXPECT_RC=1"
            "REQUIRED_SUBSTRINGS=1 issue(s)|value != nullptr"
            "FORBID_SUBSTRING=nested-assert-continued")
    gentest_add_cmake_script_test(
        NAME libassert_assert_inside_expect_lambda_stops_case
        PROG $<TARGET_FILE:${PROJECT_NAME}_libassert_tests>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
        ARGS --run=libassert/assert_inside_expect_lambda --no-color
        DEFINES
            "EXPECT_RC=1"
            "REQUIRED_SUBSTRINGS=1 issue(s)|inner failure"
            "FORBID_SUBSTRING=nested-assert-continued")
    foreach(_gentest_libassert_expect IN ITEMS expect_inside_expect_operand multiline_expect_fail)
        gentest_add_cmake_script_test(
            NAME libassert_${_gentest_libassert_expect}_continues
            PROG $<TARGET_FILE:${PROJECT_NAME}_libassert_tests>
            SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
            ARGS --run=libassert/${_gentest_libassert_expect} --no-color
            DEFINES
                "EXPECT_RC=1"
                "REQUIRED_SUBSTRINGS=2 issue(s)|expect-continued")
    endforeach()
    unset(_gentest_libassert_expect)

    # Reports store the message, so it must not contain terminal colors.
    string(ASCII 27 _gentest_escape)
    gentest_add_cmake_script_test(
        NAME libassert_message_is_plain_text
        PROG $<TARGET_FILE:${PROJECT_NAME}_libassert_tests>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
        ARGS --run=libassert/expect_eq_fail --no-color
        DEFINES
            "EXPECT_RC=1"
            "REQUIRED_SUBSTRING=Assertion failed"
            "FORBID_SUBSTRING=${_gentest_escape}")
    unset(_gentest_escape)
endif()

# Optional: no-exceptions death test for libassert integration
if(GENTEST_WITH_LIBASSERT AND GENTEST_WITH_LIBASSERT_NOEXCEPT_TESTS)
    set(target_name_noexc "${PROJECT_NAME}_libassert_noexc_tests")
    gentest_add_suite(libassert TARGET ${target_name_noexc} OUTPUT_DIR libassert_noexc NO_CTEST)
    gentest_link_mocks(${target_name_noexc} PRIVATE gentest_header_suite_mocks)

    # Disable exceptions for this target (Clang/GNU/AppleClang); MSVC uses different flags
    target_compile_options(${target_name_noexc}
        PRIVATE
            $<$<OR:$<CXX_COMPILER_ID:Clang>,$<CXX_COMPILER_ID:GNU>,$<CXX_COMPILER_ID:AppleClang>>:-fno-exceptions>
            $<$<CXX_COMPILER_ID:MSVC>:/EHs-c->)

    # Disable library throws where supported (fmt/MSVC STL); clang-cl uses Clang ID but MSVC STL.
    # fmt 11+ reads FMT_USE_EXCEPTIONS; a system fmt 10 or older reads FMT_EXCEPTIONS.
    target_compile_definitions(${target_name_noexc}
        PRIVATE
            FMT_USE_EXCEPTIONS=0
            FMT_EXCEPTIONS=0
            _HAS_EXCEPTIONS=0)

    # Link libassert into this target
    if(TARGET libassert-lib)
        target_link_libraries(${target_name_noexc} PRIVATE libassert-lib)
    elseif(TARGET libassert::assert)
        target_link_libraries(${target_name_noexc} PRIVATE libassert::assert)
    else()
        message(FATAL_ERROR "libassert not found for no-exceptions test")
    endif()

    # Death test: fatal assertion must terminate and print the adapter's message
    gentest_add_check_death(
        NAME libassert_noexc_assert_fail_death
        PROG ${target_name_noexc}
        REQUIRED_SUBSTRING "gentest: exceptions are disabled; terminating after fatal assertion"
        ARGS --run=libassert/assert_fail_simple)
endif()

# Verify descriptive predicate mismatch content
gentest_add_check_death(
    NAME mocking_predicate_mismatch_message
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "expected == 3"
    ARGS --run=failing/mocking/predicate_mismatch)

gentest_add_check_death(
    NAME check_death_required_substrings_preserves_list
    PROG gentest_failing_tests
    REQUIRED_SUBSTRINGS
        "failing/mocking/predicate_mismatch"
        "argument[0] mismatch for ::mocking::Ticker::tick: expected == 3, got 4"
    ARGS --run=failing/mocking/predicate_mismatch)

# Nice mode must not hide calls beyond a method's expectations (#261).
gentest_add_check_death(
    NAME mocking_nice_exhausted_excess_call_message
    PROG gentest_failing_tests
    REQUIRED_SUBSTRINGS
        "failing/mocking/nice_exhausted_excess_call"
        "unexpected call to ::mocking::Ticker::tick"
        "(expectation at tests/failing/cases.cpp:"
    ARGS --run=failing/mocking/nice_exhausted_excess_call)

gentest_add_check_death(
    NAME mocking_nice_times_zero_call_message
    PROG gentest_failing_tests
    REQUIRED_SUBSTRINGS
        "failing/mocking/nice_times_zero_call"
        "unexpected call to ::mocking::Ticker::tick"
        "(expectation at tests/failing/cases.cpp:"
    ARGS --run=failing/mocking/nice_times_zero_call)

# MSVC rejects the template member pointer as ambiguous, which fails the case before dispatch.
if(NOT (WIN32 AND (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")))
    gentest_add_check_death(
        NAME mocking_nice_exhausted_fallback_identity_message
        PROG gentest_failing_tests
        REQUIRED_SUBSTRINGS
            "failing/mocking/nice_exhausted_fallback_identity"
            "unexpected call to ::mocking::Ticker::tadd"
            "(expectation at tests/failing/cases.cpp:"
        ARGS --run=failing/mocking/nice_exhausted_fallback_identity)
endif()

if(WIN32 AND (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"))
    gentest_add_check_death(
        NAME mocking_ambiguous_method_pointer_message
        PROG gentest_failing_tests
        REQUIRED_SUBSTRING "ambiguous mock method pointer for ::mocking::Ticker"
        ARGS --run=failing/mocking/ambiguous_template_member_pointer)
endif()

# GitHub annotations smoke: ensure ::error lines present when enabled
gentest_add_check_death(
    NAME github_annotations_smoke
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "::error file="
    ARGS
        --run=failing/mocking/predicate_mismatch
        --github-annotations)

gentest_add_check_death(
    NAME expect_throw_location_smoke
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "EXPECT_THROW failed at tests/failing/cases.cpp:"
    ARGS --run=failing/exceptions/expect_throw_location)

gentest_add_check_death(
    NAME expect_no_throw_unknown_smoke
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "EXPECT_NO_THROW failed at tests/failing/cases.cpp:"
    ARGS --run=failing/exceptions/expect_no_throw_unknown)

gentest_add_check_death(
    NAME assert_throw_location_smoke
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "ASSERT_THROW failed at tests/failing/cases.cpp:"
    ARGS --run=failing/exceptions/assert_throw_location)

gentest_add_check_death(
    NAME assert_no_throw_unknown_smoke
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "ASSERT_NO_THROW failed at tests/failing/cases.cpp:"
    ARGS --run=failing/exceptions/assert_no_throw_unknown)

gentest_add_check_death(
    NAME expect_eq_message_values_smoke
    PROG gentest_failing_tests
    REQUIRED_SUBSTRING "comparison detail; lhs=1, rhs=2"
    ARGS --run=failing/comparison/expect_eq_message_values)

string(HEX "null function pointer diagnostic; lhs=false" _null_function_pointer_text)
gentest_add_cmake_script_test(
    NAME null_function_pointer_diagnostic
    PROG gentest_failing_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckNoTimeout.cmake
    ARGS --run=failing/comparison/null_function_pointer
    DEFINES EXPECT_RC=1 TIMEOUT_SEC=10
    ENCODED_DEFINES "REQUIRED_SUBSTRING=${_null_function_pointer_text}")
unset(_null_function_pointer_text)

string(HEX "nonnull function pointer diagnostic; lhs=true, rhs=false" _nonnull_function_pointer_text)
gentest_add_cmake_script_test(
    NAME nonnull_function_pointer_diagnostic
    PROG gentest_failing_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckNoTimeout.cmake
    ARGS --run=failing/comparison/nonnull_function_pointer
    DEFINES EXPECT_RC=1 TIMEOUT_SEC=10
    ENCODED_DEFINES "REQUIRED_SUBSTRING=${_nonnull_function_pointer_text}")
unset(_nonnull_function_pointer_text)
