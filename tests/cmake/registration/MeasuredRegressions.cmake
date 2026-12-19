set(_gentest_measured_line_files
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/bench_assert_propagation.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_call_teardown_dualfail.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_partial_setup_teardown.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_setup_assert_teardown_armed.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_setup_expect_throw.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_setup_failure_then_skip.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_setup_skip_teardown_fail.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_setup_skip_teardown_skip.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_setup_throw_teardown_armed.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_local_fixture_teardown_skip.cpp")
string(JOIN "|" _gentest_measured_line_files_arg ${_gentest_measured_line_files})
add_test(NAME regression_runtime_reporting_measured_case_lines_use___line__
    COMMAND ${CMAKE_COMMAND}
        -DFILES=${_gentest_measured_line_files_arg}
        -P ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoLiteralCaseLines.cmake)
set_property(TEST regression_runtime_reporting_measured_case_lines_use___line__ APPEND PROPERTY LABELS "cmake")
unset(_gentest_measured_line_files_arg)
unset(_gentest_measured_line_files)

gentest_add_check_counts(
    NAME regression_orchestrator_fail_fast_blocks_measured
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured>
    PASS 0
    FAIL 1
    SKIP 0
    ARGS --fail-fast)

gentest_add_check_contains(
    NAME regression_orchestrator_fail_fast_blocks_measured_lists_bench
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured>
    REQUIRED_SUBSTRING "regressions/orchestrator_fail_fast_blocks_measured/bench_should_not_run"
    ARGS --list-benches)

gentest_add_check_contains(
    NAME regression_orchestrator_fail_fast_blocks_measured_lists_jitter
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured>
    REQUIRED_SUBSTRING "regressions/orchestrator_fail_fast_blocks_measured/jitter_should_not_run"
    ARGS --list-benches)

gentest_add_cmake_script_test(
    NAME regression_orchestrator_fail_fast_blocks_measured_no_bench_call
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --fail-fast
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=orchestrator-fail-fast-test-failure"
        "FORBID_SUBSTRING=orchestrator-fail-fast-bench-phase-ran")

gentest_add_cmake_script_test(
    NAME regression_orchestrator_fail_fast_blocks_measured_no_jitter_call
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --fail-fast
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=orchestrator-fail-fast-test-failure"
        "FORBID_SUBSTRING=orchestrator-fail-fast-jitter-phase-ran")

gentest_add_check_counts(
    NAME regression_orchestrator_fail_fast_blocked_blocks_measured
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured_after_blocked>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --fail-fast)

gentest_add_check_contains(
    NAME regression_orchestrator_fail_fast_blocked_blocks_measured_lists_bench
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured_after_blocked>
    REQUIRED_SUBSTRING "regressions/orchestrator_fail_fast_blocked_blocks_measured/bench_should_not_run"
    ARGS --list-benches)

gentest_add_check_contains(
    NAME regression_orchestrator_fail_fast_blocked_blocks_measured_lists_jitter
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured_after_blocked>
    REQUIRED_SUBSTRING "regressions/orchestrator_fail_fast_blocked_blocks_measured/jitter_should_not_run"
    ARGS --list-benches)

gentest_add_cmake_script_test(
    NAME regression_orchestrator_fail_fast_blocked_blocks_measured_no_bench_call
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured_after_blocked>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --fail-fast
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=orchestrator-fail-fast-blocked-fixture"
        "FORBID_SUBSTRING=orchestrator-fail-fast-blocked-bench-phase-ran")

gentest_add_cmake_script_test(
    NAME regression_orchestrator_fail_fast_blocked_blocks_measured_no_jitter_call
    PROG $<TARGET_FILE:gentest_regression_orchestrator_fail_fast_blocks_measured_after_blocked>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --fail-fast
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=orchestrator-fail-fast-blocked-fixture"
        "FORBID_SUBSTRING=orchestrator-fail-fast-blocked-jitter-phase-ran")

gentest_add_check_exit_code(
    NAME regression_bench_setup_skip_noninfra_exit_zero
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    EXPECT_RC 0
    ARGS --run=regressions/bench_setup_skip_should_not_fail --kind=bench)

gentest_add_run_and_check_file(
    NAME regression_bench_setup_skip_noninfra_junit_skip
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_setup_skip_noninfra_junit.xml
    REQUIRED_SUBSTRING "skipped=\"1\""
    EXPECT_RC 0
    ARGS --run=regressions/bench_setup_skip_should_not_fail --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_setup_skip_noninfra_junit.xml)

gentest_add_check_exit_code(
    NAME regression_jitter_setup_skip_noninfra_exit_zero
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    EXPECT_RC 0
    ARGS --run=regressions/jitter_setup_skip_should_not_fail --kind=jitter)

gentest_add_run_and_check_file(
    NAME regression_jitter_setup_skip_noninfra_junit_skip
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_setup_skip_noninfra_junit.xml
    REQUIRED_SUBSTRING "skipped=\"1\""
    EXPECT_RC 0
    ARGS --run=regressions/jitter_setup_skip_should_not_fail --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_setup_skip_noninfra_junit.xml)

gentest_add_cmake_script_test(
    NAME regression_bench_calibration_assert_stops_after_calibration
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/bench_calibration_assert_should_stop_after_calibration
        --kind=bench
        --bench-warmup=1
        --bench-epochs=1
        --bench-min-total-time-s=0
        --bench-min-epoch-time-s=0
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=benchmark call failed for regressions/bench_calibration_assert_should_stop_after_calibration"
        "FORBID_SUBSTRING=regression marker: benchmark continued after calibration failure")

gentest_add_cmake_script_test(
    NAME regression_jitter_calibration_assert_stops_after_calibration
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/jitter_calibration_assert_should_stop_after_calibration
        --kind=jitter
        --bench-warmup=1
        --bench-epochs=1
        --bench-min-total-time-s=0
        --bench-min-epoch-time-s=0
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=jitter call failed for regressions/jitter_calibration_assert_should_stop_after_calibration"
        "FORBID_SUBSTRING=regression marker: jitter continued after calibration failure")

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_bench_local_fixture_partial_setup_failure_teardown
    JITTER_NAME regression_jitter_local_fixture_partial_setup_failure_teardown
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_partial_setup_teardown>
    RUN_PREFIX regressions/measured_local_fixture_partial_setup_teardown
    EXPECT_RC 1
    BENCH_SUBSTRING bench-second-setup-failed
    JITTER_SUBSTRING jitter-second-setup-failed)

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_generated_bench_local_fixture_partial_setup_failure_teardown
    JITTER_NAME regression_generated_jitter_local_fixture_partial_setup_failure_teardown
    PROG $<TARGET_FILE:gentest_regression_mg_lf_partial_teardown>
    RUN_PREFIX regressions/measured_generated_local_fixture_partial_setup_teardown
    EXPECT_RC 1
    BENCH_SUBSTRING generated-bench-second-setup-failed
    JITTER_SUBSTRING generated-jitter-second-setup-failed
    BENCH_EXTRA_FORBID "regression marker: generated bench local teardown missing after setup failure"
    JITTER_EXTRA_FORBID "regression marker: generated jitter local teardown missing after setup failure")

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_bench_local_fixture_setup_assert_teardown_armed
    JITTER_NAME regression_jitter_local_fixture_setup_assert_teardown_armed
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_assert_teardown_armed>
    RUN_PREFIX regressions/measured_local_fixture_setup_assert_teardown_armed
    EXPECT_RC 1
    BENCH_SUBSTRING bench-setup-fatal-assert-marker
    JITTER_SUBSTRING jitter-setup-fatal-assert-marker
    BENCH_EXTRA_FORBID "regression marker: bench call executed after setup assert"
    JITTER_EXTRA_FORBID "regression marker: jitter call executed after setup assert")

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_setup_assert_teardown_armed_junit_reports_detail
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_assert_teardown_armed>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_assert_teardown_armed_detail.xml
    REQUIRED_SUBSTRING "bench-setup-fatal-assert-marker"
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_assert_teardown_armed/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_assert_teardown_armed_detail.xml)

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_setup_assert_teardown_armed_junit_reports_location
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_assert_teardown_armed>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_assert_teardown_armed_location.xml
    REQUIRED_SUBSTRING "tests/regressions/measured_local_fixture_setup_assert_teardown_armed.cpp:"
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_assert_teardown_armed/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_assert_teardown_armed_location.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_setup_assert_teardown_armed_junit_reports_detail
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_assert_teardown_armed>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_assert_teardown_armed_detail.xml
    REQUIRED_SUBSTRING "jitter-setup-fatal-assert-marker"
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_assert_teardown_armed/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_assert_teardown_armed_detail.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_setup_assert_teardown_armed_junit_reports_location
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_assert_teardown_armed>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_assert_teardown_armed_location.xml
    REQUIRED_SUBSTRING "tests/regressions/measured_local_fixture_setup_assert_teardown_armed.cpp:"
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_assert_teardown_armed/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_assert_teardown_armed_location.xml)

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_bench_local_fixture_setup_throw_teardown_armed
    JITTER_NAME regression_jitter_local_fixture_setup_throw_teardown_armed
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_throw_teardown_armed>
    RUN_PREFIX regressions/measured_local_fixture_setup_throw_teardown_armed
    EXPECT_RC 1
    BENCH_SUBSTRING bench-setup-throws
    JITTER_SUBSTRING jitter-setup-throws)

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_call_teardown_dualfail_reports_teardown_detail
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=bench-teardown-phase-failure-marker")

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_call_teardown_dualfail_reports_call_detail
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=bench-call-phase-failure-marker")

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_call_teardown_dualfail_reports_phase_classification
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=call+teardown failed for regressions/measured_local_fixture_call_teardown_dualfail/bench")

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_call_teardown_dualfail_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_call_teardown_dualfail_failure.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_call_teardown_dualfail_failure.xml)

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_call_teardown_dualfail_junit_preserves_time
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_call_teardown_dualfail_time.xml
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_call_teardown_dualfail_time.xml"
        "FORMAT=JUNIT"
        "ITEM_NAME=regressions/measured_local_fixture_call_teardown_dualfail/bench"
        "REQUIRED_SUBSTRING=failures=\"1\""
        "EXPECT_RC=1")

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_call_teardown_dualfail_junit_not_skipped
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_call_teardown_dualfail_not_skipped.xml
    REQUIRED_SUBSTRING "skipped=\"0\""
    EXPECT_RC 1
    FORBID_SUBSTRINGS "<skipped" "skipped=\"1\""
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_call_teardown_dualfail_not_skipped.xml)

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_call_teardown_dualfail_reports_teardown_detail
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=jitter-teardown-phase-failure-marker")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_call_teardown_dualfail_reports_call_detail
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=jitter-call-phase-failure-marker")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_call_teardown_dualfail_reports_phase_classification
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=call+teardown failed for regressions/measured_local_fixture_call_teardown_dualfail/jitter")

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_call_teardown_dualfail_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_call_teardown_dualfail_failure.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_call_teardown_dualfail_failure.xml)

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_call_teardown_dualfail_junit_preserves_time
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_call_teardown_dualfail_time.xml
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_call_teardown_dualfail_time.xml"
        "FORMAT=JUNIT"
        "ITEM_NAME=regressions/measured_local_fixture_call_teardown_dualfail/jitter"
        "REQUIRED_SUBSTRING=failures=\"1\""
        "EXPECT_RC=1")

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_call_teardown_dualfail_junit_not_skipped
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_call_teardown_dualfail_not_skipped.xml
    REQUIRED_SUBSTRING "skipped=\"0\""
    EXPECT_RC 1
    FORBID_SUBSTRINGS "<skipped" "skipped=\"1\""
    ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_call_teardown_dualfail_not_skipped.xml)

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_setup_skip_teardown_fail_reports_setup_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/bench --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=bench-setup-skip-marker"
        "FORBID_SUBSTRINGS=regression marker: bench call executed after setup skip")

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_setup_skip_teardown_fail_reports_teardown_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/bench --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=bench-teardown-fail-marker"
        "FORBID_SUBSTRINGS=regression marker: bench call executed after setup skip")

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_setup_skip_teardown_fail_reports_phase_classification
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/bench --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=setup+teardown failed for regressions/measured_local_fixture_setup_skip_teardown_fail/bench"
        "FORBID_SUBSTRINGS=regression marker: bench call executed after setup skip")

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_setup_skip_teardown_fail_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_skip_teardown_fail_failure.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_skip_teardown_fail_failure.xml)

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_setup_skip_teardown_fail_junit_not_skipped
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_skip_teardown_fail_not_skipped.xml
    REQUIRED_SUBSTRING "skipped=\"0\""
    EXPECT_RC 1
    FORBID_SUBSTRING "<skipped"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_skip_teardown_fail_not_skipped.xml)

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_setup_skip_teardown_fail_reports_setup_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=jitter-setup-skip-marker"
        "FORBID_SUBSTRINGS=regression marker: jitter call executed after setup skip")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_setup_skip_teardown_fail_reports_teardown_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=jitter-teardown-fail-marker"
        "FORBID_SUBSTRINGS=regression marker: jitter call executed after setup skip")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_setup_skip_teardown_fail_reports_phase_classification
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=setup+teardown failed for regressions/measured_local_fixture_setup_skip_teardown_fail/jitter"
        "FORBID_SUBSTRINGS=regression marker: jitter call executed after setup skip")

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_setup_skip_teardown_fail_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_skip_teardown_fail_failure.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_skip_teardown_fail_failure.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_setup_skip_teardown_fail_junit_not_skipped
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_skip_teardown_fail_not_skipped.xml
    REQUIRED_SUBSTRING "skipped=\"0\""
    EXPECT_RC 1
    FORBID_SUBSTRING "<skipped"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_skip_teardown_fail_not_skipped.xml)

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_setup_skip_teardown_skip_reports_setup_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_skip/bench --kind=bench
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=bench-setup-skip-only-marker"
        "FORBID_SUBSTRINGS=regression marker: bench call executed after setup skip/teardown skip")

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_setup_skip_teardown_skip_reports_teardown_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_skip/bench --kind=bench
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=bench-teardown-skip-only-marker"
        "FORBID_SUBSTRINGS=regression marker: bench call executed after setup skip/teardown skip")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_setup_skip_teardown_skip_reports_setup_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_skip/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=jitter-setup-skip-only-marker"
        "FORBID_SUBSTRINGS=regression marker: jitter call executed after setup skip/teardown skip")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_setup_skip_teardown_skip_reports_teardown_issue
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_skip/jitter --kind=jitter
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=jitter-teardown-skip-only-marker"
        "FORBID_SUBSTRINGS=regression marker: jitter call executed after setup skip/teardown skip")

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_bench_local_fixture_setup_failure_then_skip_reports_failure
    JITTER_NAME regression_jitter_local_fixture_setup_failure_then_skip_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_failure_then_skip>
    RUN_PREFIX regressions/measured_local_fixture_setup_failure_then_skip
    EXPECT_RC 1
    BENCH_SUBSTRING "bench-setup-failure-before-skip-marker"
    JITTER_SUBSTRING "jitter-setup-failure-before-skip-marker"
    BENCH_EXTRA_FORBID "bench-setup-skip-after-failure-marker|[ SKIP ] regressions/measured_local_fixture_setup_failure_then_skip/bench"
    JITTER_EXTRA_FORBID "jitter-setup-skip-after-failure-marker|[ SKIP ] regressions/measured_local_fixture_setup_failure_then_skip/jitter")

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_bench_local_fixture_setup_expect_throw_reports_throw
    JITTER_NAME regression_jitter_local_fixture_setup_expect_throw_reports_throw
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_expect_throw>
    RUN_PREFIX regressions/measured_local_fixture_setup_expect_throw
    EXPECT_RC 1
    BENCH_SUBSTRING "std::exception: bench-setup-throw-after-expect-marker"
    JITTER_SUBSTRING "std::exception: jitter-setup-throw-after-expect-marker"
    BENCH_EXTRA_FORBID "regression marker: bench call executed after setup expect+throw"
    JITTER_EXTRA_FORBID "regression marker: jitter call executed after setup expect+throw")

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_setup_failure_then_skip_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_failure_then_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_failure_then_skip_failure.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_failure_then_skip/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_failure_then_skip_failure.xml)

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_setup_failure_then_skip_junit_not_skipped
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_failure_then_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_failure_then_skip_not_skipped.xml
    REQUIRED_SUBSTRING "skipped=\"0\""
    EXPECT_RC 1
    FORBID_SUBSTRING "<skipped"
    ARGS --run=regressions/measured_local_fixture_setup_failure_then_skip/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_setup_failure_then_skip_not_skipped.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_setup_failure_then_skip_junit_reports_failure
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_failure_then_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_failure_then_skip_failure.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/measured_local_fixture_setup_failure_then_skip/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_failure_then_skip_failure.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_setup_failure_then_skip_junit_not_skipped
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_failure_then_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_failure_then_skip_not_skipped.xml
    REQUIRED_SUBSTRING "skipped=\"0\""
    EXPECT_RC 1
    FORBID_SUBSTRING "<skipped"
    ARGS --run=regressions/measured_local_fixture_setup_failure_then_skip/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_setup_failure_then_skip_not_skipped.xml)

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_bench_local_fixture_teardown_skip_reports_reason
    JITTER_NAME regression_jitter_local_fixture_teardown_skip_reports_reason
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    RUN_PREFIX regressions/measured_local_fixture_teardown_skip
    EXPECT_RC 0
    BENCH_SUBSTRING bench-teardown-skip-only-marker
    JITTER_SUBSTRING jitter-teardown-skip-only-marker
    BENCH_EXTRA_FORBID "(0 ms)"
    JITTER_EXTRA_FORBID "(0 ms)")

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_teardown_skip_zero_budget_still_reports_nonzero_ms
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/measured_local_fixture_teardown_skip/bench
        --kind=bench
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --bench-max-total-time-s=0
        --bench-warmup=0
        --bench-epochs=1
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=bench-teardown-skip-only-marker"
        "FORBID_SUBSTRING=(0 ms)")

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_teardown_skip_zero_budget_still_reports_nonzero_ms
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/measured_local_fixture_teardown_skip/jitter
        --kind=jitter
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --bench-max-total-time-s=0
        --bench-warmup=0
        --bench-epochs=1
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=jitter-teardown-skip-only-marker"
        "FORBID_SUBSTRING=(0 ms)")

gentest_add_run_and_check_file(
    NAME regression_bench_local_fixture_teardown_skip_junit_reports_skip
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_teardown_skip_reports_skip.xml
    REQUIRED_SUBSTRING "skipped=\"1\""
    EXPECT_RC 0
    ARGS --run=regressions/measured_local_fixture_teardown_skip/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_teardown_skip_reports_skip.xml)

gentest_add_cmake_script_test(
    NAME regression_bench_local_fixture_teardown_skip_junit_preserves_time
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
    ARGS --run=regressions/measured_local_fixture_teardown_skip/bench --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_teardown_skip_time.xml
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/bench_local_fixture_teardown_skip_time.xml"
        "FORMAT=JUNIT"
        "ITEM_NAME=regressions/measured_local_fixture_teardown_skip/bench"
        "REQUIRED_SUBSTRING=skipped=\"1\""
        "EXPECT_RC=0")

gentest_add_run_and_check_file(
    NAME regression_jitter_local_fixture_teardown_skip_junit_reports_skip
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_teardown_skip_reports_skip.xml
    REQUIRED_SUBSTRING "skipped=\"1\""
    EXPECT_RC 0
    ARGS --run=regressions/measured_local_fixture_teardown_skip/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_teardown_skip_reports_skip.xml)

gentest_add_cmake_script_test(
    NAME regression_jitter_local_fixture_teardown_skip_junit_preserves_time
    PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
    ARGS --run=regressions/measured_local_fixture_teardown_skip/jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_teardown_skip_time.xml
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/jitter_local_fixture_teardown_skip_time.xml"
        "FORMAT=JUNIT"
        "ITEM_NAME=regressions/measured_local_fixture_teardown_skip/jitter"
        "REQUIRED_SUBSTRING=skipped=\"1\""
        "EXPECT_RC=0")

if(GENTEST_ENABLE_ALLURE_TESTS)
    gentest_add_cmake_script_test(
        NAME regression_bench_local_fixture_teardown_skip_allure_reports_skip
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
        SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
        ARGS --run=regressions/measured_local_fixture_teardown_skip/bench --kind=bench --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_teardown_skip
        DEFINES
            "FILE=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_teardown_skip/*-0-result.json"
            "FORMAT=ALLURE"
            "REQUIRED_SUBSTRING=\"status\":\"skipped\""
            "EXPECT_RC=0")

    gentest_add_cmake_script_test(
        NAME regression_jitter_local_fixture_teardown_skip_allure_reports_skip
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_teardown_skip>
        SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
        ARGS --run=regressions/measured_local_fixture_teardown_skip/jitter --kind=jitter --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_teardown_skip
        DEFINES
            "FILE=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_teardown_skip/*-0-result.json"
            "FORMAT=ALLURE"
            "REQUIRED_SUBSTRING=\"status\":\"skipped\""
            "EXPECT_RC=0")

    gentest_add_run_and_check_file(
        NAME regression_bench_local_fixture_call_teardown_dualfail_allure_reports_failure
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_call_teardown_dualfail/*-0-result.json
        REQUIRED_SUBSTRING "\"status\":\"failed\""
        EXPECT_RC 1
        ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_call_teardown_dualfail)

    gentest_add_cmake_script_test(
        NAME regression_bench_local_fixture_call_teardown_dualfail_allure_preserves_time
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
        SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
        ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/bench --kind=bench --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_call_teardown_dualfail_time
        DEFINES
            "FILE=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_call_teardown_dualfail_time/*-0-result.json"
            "FORMAT=ALLURE"
            "REQUIRED_SUBSTRING=\"status\":\"failed\""
            "EXPECT_RC=1")

    gentest_add_run_and_check_file(
        NAME regression_jitter_local_fixture_call_teardown_dualfail_allure_reports_failure
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_call_teardown_dualfail/*-0-result.json
        REQUIRED_SUBSTRING "\"status\":\"failed\""
        EXPECT_RC 1
        ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_call_teardown_dualfail)

    gentest_add_cmake_script_test(
        NAME regression_jitter_local_fixture_call_teardown_dualfail_allure_preserves_time
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_call_teardown_dualfail>
        SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
        ARGS --run=regressions/measured_local_fixture_call_teardown_dualfail/jitter --kind=jitter --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_call_teardown_dualfail_time
        DEFINES
            "FILE=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_call_teardown_dualfail_time/*-0-result.json"
            "FORMAT=ALLURE"
            "REQUIRED_SUBSTRING=\"status\":\"failed\""
            "EXPECT_RC=1")

    gentest_add_run_and_check_file(
        NAME regression_bench_local_fixture_setup_skip_teardown_fail_allure_reports_failure
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_setup_skip_teardown_fail/*-0-result.json
        REQUIRED_SUBSTRING "\"status\":\"failed\""
        EXPECT_RC 1
        ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/bench --kind=bench --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_local_fixture_setup_skip_teardown_fail)

    gentest_add_run_and_check_file(
        NAME regression_jitter_local_fixture_setup_skip_teardown_fail_allure_reports_failure
        PROG $<TARGET_FILE:gentest_regression_measured_local_fixture_setup_skip_teardown_fail>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_setup_skip_teardown_fail/*-0-result.json
        REQUIRED_SUBSTRING "\"status\":\"failed\""
        EXPECT_RC 1
        ARGS --run=regressions/measured_local_fixture_setup_skip_teardown_fail/jitter --kind=jitter --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_local_fixture_setup_skip_teardown_fail)
endif()

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_generated_bench_local_fixture_setup_throw_teardown_armed
    JITTER_NAME regression_generated_jitter_local_fixture_setup_throw_teardown_armed
    PROG $<TARGET_FILE:gentest_regression_mg_lf_setup_throw_teardown>
    RUN_PREFIX regressions/measured_generated_local_fixture_setup_throw_teardown_armed
    EXPECT_RC 1
    BENCH_SUBSTRING generated-bench-setup-throws
    JITTER_SUBSTRING generated-jitter-setup-throws
    BENCH_EXTRA_FORBID "regression marker: generated bench teardown not armed before setup"
    JITTER_EXTRA_FORBID "regression marker: generated jitter teardown not armed before setup")

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_generated_noexceptions_bench_local_fixture_partial_setup_failure_teardown
    JITTER_NAME regression_generated_noexceptions_jitter_local_fixture_partial_setup_failure_teardown
    PROG $<TARGET_FILE:gentest_regression_mg_lf_partial_teardown_noexc>
    RUN_PREFIX regressions/measured_generated_local_fixture_partial_setup_teardown
    EXPECT_RC 1
    BENCH_SUBSTRING generated-bench-second-setup-failed
    JITTER_SUBSTRING generated-jitter-second-setup-failed
    BENCH_EXTRA_FORBID "regression marker: generated bench local teardown missing after setup failure"
    JITTER_EXTRA_FORBID "regression marker: generated jitter local teardown missing after setup failure")

_gentest_add_measured_pair_no_substring_checks(
    BENCH_NAME regression_generated_noexceptions_bench_local_fixture_setup_throw_teardown_armed
    JITTER_NAME regression_generated_noexceptions_jitter_local_fixture_setup_throw_teardown_armed
    PROG $<TARGET_FILE:gentest_regression_mg_lf_setup_throw_teardown_noexc>
    RUN_PREFIX regressions/measured_generated_local_fixture_setup_throw_teardown_armed
    EXPECT_RC 1
    BENCH_SUBSTRING generated-bench-setup-throws
    JITTER_SUBSTRING generated-jitter-setup-throws
    BENCH_EXTRA_FORBID "regression marker: generated bench teardown not armed before setup"
    JITTER_EXTRA_FORBID "regression marker: generated jitter teardown not armed before setup")
