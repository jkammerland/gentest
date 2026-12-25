gentest_add_check_counts(
    NAME regression_shared_fixture_setup_skip_free
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 2
    EXPECT_RC 1)

# A build without exceptions cannot unwind out of the case, but reports the same
# outcome.
gentest_add_check_counts(
    NAME regression_shared_fixture_setup_failure_noexceptions
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_failure_noexceptions>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 6
    EXPECT_RC 1)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_failure_noexceptions_skips_bodies
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_failure_noexceptions>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=intentional shared setup failure"
        "FORBID_SUBSTRING=shared-setup-failure-noexc-body-ran")

gentest_add_check_counts(
    NAME regression_shared_fixture_setup_skip_member
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 2
    EXPECT_RC 1)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_member_junit_reports_blocked_outcome
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip>
    FILE ${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip.xml
    REQUIRED_SUBSTRING "tests=\"2\" failures=\"0\" skipped=\"0\" errors=\"4\""
    EXPECT_RC 1
    ARGS --kind=test --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_member_junit_reports_suite_case_blocked_element
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip>
    FILE ${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_suite_failure_tag.xml
    REQUIRED_SUBSTRING "name=\"regressions/member_shared_setup_skip/suite_member\" time=\"0.000000000\">
    <error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'regressions::NullMemberSuiteFixture': fixture allocation failed\"/>"
    EXPECT_RC 1
    ARGS --kind=test --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_suite_failure_tag.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_member_junit_reports_global_case_blocked_element
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip>
    FILE ${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_global_failure_tag.xml
    REQUIRED_SUBSTRING "name=\"regressions/member_shared_setup_skip/global_member\" time=\"0.000000000\">
    <error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'regressions::NullMemberGlobalFixture': fixture allocation failed\"/>"
    EXPECT_RC 1
    ARGS --kind=test --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_global_failure_tag.xml)

gentest_add_check_counts(
    NAME regression_shared_fixture_setup_skip_fail_fast
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --fail-fast)

gentest_add_check_counts(
    NAME regression_shared_fixture_setup_skip_member_fail_fast
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --fail-fast)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_junit_reports_blocked_outcome
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip.xml
    REQUIRED_SUBSTRING "tests=\"2\" failures=\"0\" skipped=\"0\" errors=\"4\""
    EXPECT_RC 1
    ARGS --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_junit_reports_global_case_blocked_element
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_global_failure_tag.xml
    REQUIRED_SUBSTRING "<error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'regressions::shared_setup_skip::NullGlobalFx': fixture allocation returned null\"/>"
    EXPECT_RC 1
    ARGS --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_global_failure_tag.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_junit_reports_suite_case_blocked_element
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_suite_failure_tag.xml
    REQUIRED_SUBSTRING "<error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'regressions::shared_setup_skip::NullSuiteFx': fixture allocation returned null\"/>"
    EXPECT_RC 1
    ARGS --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_suite_failure_tag.xml)

gentest_add_check_counts(
    NAME regression_shared_fixture_manual_free_blocked_counts
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 4
    EXPECT_RC 1)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_create_skip_junit
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_skip.xml
    REQUIRED_SUBSTRING "blocked: shared fixture unavailable for 'regressions::manual_free_blocked::CreateSkipFx'"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/create_skip --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_skip.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_create_assert_junit
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_assert.xml
    REQUIRED_SUBSTRING "blocked: shared fixture unavailable for 'regressions::manual_free_blocked::CreateAssertFx'"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/create_assert --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_assert.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_setup_skip_junit
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_skip.xml
    REQUIRED_SUBSTRING "blocked: shared fixture unavailable for 'regressions::manual_free_blocked::SetupSkipFx'"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/setup_skip --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_skip.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_setup_assert_junit
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_assert.xml
    REQUIRED_SUBSTRING "blocked: shared fixture unavailable for 'regressions::manual_free_blocked::SetupAssertFx'"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/setup_assert --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_assert.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_create_skip_junit_preserves_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_skip_reason.xml
    REQUIRED_SUBSTRING "manual-free-create-skip"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/create_skip --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_skip_reason.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_setup_skip_junit_preserves_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_skip_reason.xml
    REQUIRED_SUBSTRING "manual-free-setup-skip"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/setup_skip --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_skip_reason.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_create_assert_junit_preserves_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_assert_reason.xml
    REQUIRED_SUBSTRING "manual-free-create-assert"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/create_assert --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_create_assert_reason.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_free_blocked_setup_assert_junit_preserves_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_free_blocked>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_assert_reason.xml
    REQUIRED_SUBSTRING "manual-free-setup-assert"
    EXPECT_RC 1
    ARGS --run=regressions/manual_free_blocked/setup_assert --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_manual_free_setup_assert_reason.xml)

gentest_add_check_death(
    NAME regression_shared_fixture_setup_skip_bench
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    REQUIRED_SUBSTRING "shared fixture unavailable for 'regressions::shared_setup_skip_bench_jitter::NullSuiteFx': fixture allocation returned null"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/suite_bench --kind=bench)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_bench_junit_reports_blocked
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench.xml
    REQUIRED_SUBSTRING "tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"2\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_setup_skip_bench_jitter/suite_bench --kind=bench --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench.xml)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_bench_junit_reports_blocked_element
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/suite_bench --kind=bench --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench_not_skipped.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench_not_skipped.xml"
        "REQUIRED_SUBSTRING=<error type=\"blocked\" message=\"blocked: shared fixture unavailable"
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_bench_junit_reports_blocked_contract
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/suite_bench --kind=bench --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench_blocked_contract.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench_blocked_contract.xml"
        "REQUIRED_SUBSTRING=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"2\""
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_bench_junit_preserves_time
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/suite_bench --kind=bench --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench_time.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_bench_time.xml"
        "FORMAT=JUNIT"
        "ITEM_NAME=regressions/shared_setup_skip_bench_jitter/regressions/shared_setup_skip_bench_jitter/suite_bench"
        "REQUIRED_SUBSTRING=failures=\"0\""
        "EXPECT_RC=1")

gentest_add_check_death(
    NAME regression_shared_fixture_setup_skip_jitter
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    REQUIRED_SUBSTRING "shared fixture unavailable for 'regressions::shared_setup_skip_bench_jitter::NullGlobalFx': fixture allocation returned null"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/global_jitter --kind=jitter)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_setup_skip_jitter_junit_reports_blocked
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter.xml
    REQUIRED_SUBSTRING "tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"2\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_setup_skip_bench_jitter/global_jitter --kind=jitter --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter.xml)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_jitter_junit_reports_blocked_element
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/global_jitter --kind=jitter --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter_not_skipped.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter_not_skipped.xml"
        "REQUIRED_SUBSTRING=<error type=\"blocked\" message=\"blocked: shared fixture unavailable"
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_jitter_junit_reports_blocked_contract
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/global_jitter --kind=jitter --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter_blocked_contract.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter_blocked_contract.xml"
        "REQUIRED_SUBSTRING=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"2\""
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_jitter_junit_preserves_time
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckReportTime.cmake"
    ARGS --run=regressions/shared_setup_skip_bench_jitter/global_jitter --kind=jitter --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter_time.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_shared_fixture_setup_skip_jitter_time.xml"
        "FORMAT=JUNIT"
        "ITEM_NAME=regressions/shared_setup_skip_bench_jitter/regressions/shared_setup_skip_bench_jitter/global_jitter"
        "REQUIRED_SUBSTRING=failures=\"0\""
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_setup_skip_measured_fail_fast_stops_before_jitter
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --fail-fast
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=regressions/shared_setup_skip_bench_jitter/suite_bench"
        "FORBID_SUBSTRING=regressions/shared_setup_skip_bench_jitter/global_jitter")

gentest_add_check_death(
    NAME regression_member_shared_fixture_setup_skip_measured_bench
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    REQUIRED_SUBSTRING "shared fixture unavailable for 'regressions::MissingBenchSuiteFixture': fixture not registered"
    ARGS --run=regressions/member_shared_setup_skip_measured/bench_member --kind=bench)

gentest_add_cmake_script_test(
    NAME regression_member_shared_fixture_setup_skip_measured_bench_reports_blocked_not_failure
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/member_shared_setup_skip_measured/bench_member --kind=bench
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ BLOCKED ] regressions/member_shared_setup_skip_measured/bench_member"
        "FORBID_SUBSTRING=[ FAIL ] regressions/member_shared_setup_skip_measured/bench_member")

gentest_add_check_death(
    NAME regression_member_shared_fixture_setup_skip_measured_bench_summary_blocked_count
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    REQUIRED_SUBSTRING "Summary: passed 0/1; failed 0; skipped 0; blocked 1; xfail 0; xpass 0."
    ARGS --run=regressions/member_shared_setup_skip_measured/bench_member --kind=bench)

gentest_add_cmake_script_test(
    NAME regression_member_shared_fixture_setup_skip_measured_bench_junit_reports_blocked
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/member_shared_setup_skip_measured/bench_member --kind=bench --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_bench.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_bench.xml"
        "REQUIRED_SUBSTRING=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"1\""
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_member_shared_fixture_setup_skip_measured_bench_junit_reports_blocked_contract
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/member_shared_setup_skip_measured/bench_member --kind=bench --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_bench_blocked_contract.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_bench_blocked_contract.xml"
        "REQUIRED_SUBSTRING=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"1\""
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_check_death(
    NAME regression_member_shared_fixture_setup_skip_measured_jitter
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    REQUIRED_SUBSTRING "shared fixture unavailable for 'regressions::MissingJitterGlobalFixture': fixture not registered"
    ARGS --run=regressions/member_shared_setup_skip_measured/jitter_member --kind=jitter)

gentest_add_cmake_script_test(
    NAME regression_member_shared_fixture_setup_skip_measured_jitter_reports_blocked_not_failure
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/member_shared_setup_skip_measured/jitter_member --kind=jitter
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ BLOCKED ] regressions/member_shared_setup_skip_measured/jitter_member"
        "FORBID_SUBSTRING=[ FAIL ] regressions/member_shared_setup_skip_measured/jitter_member")

gentest_add_check_death(
    NAME regression_member_shared_fixture_setup_skip_measured_jitter_summary_blocked_count
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    REQUIRED_SUBSTRING "Summary: passed 0/1; failed 0; skipped 0; blocked 1; xfail 0; xpass 0."
    ARGS --run=regressions/member_shared_setup_skip_measured/jitter_member --kind=jitter)

gentest_add_cmake_script_test(
    NAME regression_member_shared_fixture_setup_skip_measured_jitter_junit_reports_blocked
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/member_shared_setup_skip_measured/jitter_member --kind=jitter --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_jitter.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_jitter.xml"
        "REQUIRED_SUBSTRING=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"1\""
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME regression_member_shared_fixture_setup_skip_measured_jitter_junit_reports_blocked_contract
    PROG $<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>
    SCRIPT "${PROJECT_SOURCE_DIR}/cmake/RunAndCheckFile.cmake"
    ARGS --run=regressions/member_shared_setup_skip_measured/jitter_member --kind=jitter --junit=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_jitter_blocked_contract.xml
    DEFINES
        "FILE=${CMAKE_BINARY_DIR}/regression_member_shared_fixture_setup_skip_measured_jitter_blocked_contract.xml"
        "REQUIRED_SUBSTRING=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"1\""
        "FORBID_SUBSTRING=<failure"
        "EXPECT_RC=1")

gentest_add_check_death(
    NAME regression_shared_fixture_duplicate_registration_rejected
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_duplicate_registration>
    REQUIRED_SUBSTRING "registered multiple times with conflicting callbacks"
    ARGS --run=regressions/shared_fixture_duplicate_registration/smoke --kind=test)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_duplicate_registration_junit_reports_error
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_duplicate_registration>
    FILE ${CMAKE_BINARY_DIR}/regression_shared_fixture_duplicate_registration.xml
    REQUIRED_SUBSTRING "errors=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_duplicate_registration/smoke --kind=test --junit=${CMAKE_BINARY_DIR}/regression_shared_fixture_duplicate_registration.xml)

gentest_add_check_death(
    NAME regression_shared_fixture_duplicate_registration_summary_failed_count
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_duplicate_registration>
    REQUIRED_SUBSTRING "Summary: passed 1/1; failed 1; skipped 0; blocked 0; xfail 0; xpass 0."
    ARGS --run=regressions/shared_fixture_duplicate_registration/smoke --kind=test)

gentest_add_check_death(
    NAME regression_shared_fixture_scope_conflict_rejected
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_scope_conflict>
    REQUIRED_SUBSTRING "registered with conflicting scopes."
    ARGS --run=regressions/shared_fixture_scope_conflict/smoke --kind=test)

gentest_add_check_counts(
    NAME regression_shared_fixture_duplicate_registration_idempotent_accepted
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_duplicate_registration_idempotent>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_duplicate_registration_idempotent/smoke --kind=test)

gentest_add_check_counts(
    NAME regression_shared_fixture_ordering_is_stable
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_ordering>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_ordering/uses_b --kind=test)

set(_gentest_shared_fixture_blocked_reason_regressions
    "regression_shared_fixture_manual_create_throw|gentest_regression_shared_fixture_manual_create_throw_skip|regressions/shared_fixture_manual_create_throw_skip/member_case|manual-create-throw"
    "regression_shared_fixture_manual_create_skip|gentest_regression_shared_fixture_manual_create_skip|regressions/shared_fixture_manual_create_skip/member_case|manual-create-skip"
    "regression_shared_fixture_manual_create_assert|gentest_regression_shared_fixture_manual_create_assert_skip|regressions/shared_fixture_manual_create_assert_skip/member_case|manual-create-assert"
    "regression_shared_fixture_manual_create_expect|gentest_regression_shared_fixture_manual_create_expect_skip|regressions/shared_fixture_manual_create_expect_skip/member_case|manual-create-expect"
    "regression_shared_fixture_manual_setup_assert|gentest_regression_shared_fixture_manual_setup_assert_skip|regressions/shared_fixture_manual_setup_assert_skip/member_case|manual-setup-assert"
    "regression_shared_fixture_manual_setup_skip|gentest_regression_shared_fixture_manual_setup_skip|regressions/shared_fixture_manual_setup_skip/member_case|fixture setup failed: manual-setup-skip"
    "regression_shared_fixture_manual_setup_throw|gentest_regression_shared_fixture_manual_setup_throw_skip|regressions/shared_fixture_manual_setup_throw_skip/member_case|manual-setup-throw"
    "regression_shared_fixture_missing_factory|gentest_regression_shared_fixture_missing_factory_skip|regressions/shared_fixture_missing_factory_skip/member_case|missing factory")

foreach(_gentest_shared_fixture_blocked_reason_regression IN LISTS _gentest_shared_fixture_blocked_reason_regressions)
    string(REPLACE "|" ";" _gentest_shared_fixture_blocked_reason_fields "${_gentest_shared_fixture_blocked_reason_regression}")
    list(GET _gentest_shared_fixture_blocked_reason_fields 0 _gentest_shared_fixture_blocked_reason_name)
    list(GET _gentest_shared_fixture_blocked_reason_fields 1 _gentest_shared_fixture_blocked_reason_prog)
    list(GET _gentest_shared_fixture_blocked_reason_fields 2 _gentest_shared_fixture_blocked_reason_run)
    list(GET _gentest_shared_fixture_blocked_reason_fields 3 _gentest_shared_fixture_blocked_reason_substring)

    _gentest_add_shared_fixture_blocked_reason_regression(
        NAME_PREFIX ${_gentest_shared_fixture_blocked_reason_name}
        PROG ${_gentest_shared_fixture_blocked_reason_prog}
        RUN ${_gentest_shared_fixture_blocked_reason_run}
        REQUIRED_SUBSTRING ${_gentest_shared_fixture_blocked_reason_substring})
endforeach()
unset(_gentest_shared_fixture_blocked_reason_regressions)
unset(_gentest_shared_fixture_blocked_reason_regression)
unset(_gentest_shared_fixture_blocked_reason_fields)
unset(_gentest_shared_fixture_blocked_reason_name)
unset(_gentest_shared_fixture_blocked_reason_prog)
unset(_gentest_shared_fixture_blocked_reason_run)
unset(_gentest_shared_fixture_blocked_reason_substring)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_setup_assert_runs_teardown
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_assert_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_setup_assert_skip/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=manual-setup-assert-teardown-ran")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_setup_skip_runs_teardown
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_setup_skip/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=manual-setup-skip-teardown-ran")

gentest_add_check_counts(
    NAME regression_shared_fixture_manual_create_stale_bench_error_cleared
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_stale_bench_error>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_manual_create_stale_bench_error/member_case --kind=test)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_create_stale_bench_error_not_reported
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_stale_bench_error>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_create_stale_bench_error/member_case --kind=test
    DEFINES
        "EXPECT_RC=0"
        "FORBID_SUBSTRING=stale-bench-error-marker")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_create_expect_throw_reports_both
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_expect_throw>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_create_expect_throw/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=manual-create-expect-before-throw|std::exception: manual-create-throw-after-expect")

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_setup_expect_throw_reports_both
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_expect_throw>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_setup_expect_throw/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=manual-setup-expect-before-throw|std::exception: manual-setup-throw-after-expect")

gentest_add_check_counts(
    NAME regression_shared_fixture_manual_create_expect_skip_precedence_blocked
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_expect_skip_precedence>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_create_expect_skip_precedence/member_case --kind=test)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_create_expect_skip_precedence_reports_failure_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_expect_skip_precedence>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_create_expect_skip_precedence/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=manual-create-expect-before-skip"
        "FORBID_SUBSTRING=manual-create-skip-after-failure")

gentest_add_check_counts(
    NAME regression_shared_fixture_manual_setup_expect_skip_precedence_blocked
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_expect_skip_precedence>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_setup_expect_skip_precedence/member_case --kind=test)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_setup_expect_skip_precedence_reports_failure_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_expect_skip_precedence>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_setup_expect_skip_precedence/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=manual-setup-expect-before-skip"
        "FORBID_SUBSTRING=manual-setup-skip-after-failure")

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_create_assert_junit_reports_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_reason.xml
    REQUIRED_SUBSTRING "manual-create-assert"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_create_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_reason.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_create_assert_junit_reports_blocked_outcome
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_mixed_outcome.xml
    REQUIRED_SUBSTRING "failures=\"0\" skipped=\"0\" errors=\"2\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_create_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_mixed_outcome.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_create_assert_junit_reports_blocked_element
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_failure_tag.xml
    REQUIRED_SUBSTRING "<error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'regressions::AssertingCreateFixture': fixture allocation failed: ASSERT_TRUE  failed at tests/regressions/shared_fixture_manual_create_assert_skip.cpp:9: manual-create-assert\"/>"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_create_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_failure_tag.xml)

gentest_add_check_death(
    NAME regression_shared_fixture_manual_create_assert_reports_location
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_assert_skip>
    REQUIRED_SUBSTRING "failed at tests/regressions/shared_fixture_manual_create_assert_skip.cpp:9"
    ARGS --run=regressions/shared_fixture_manual_create_assert_skip/member_case --kind=test)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_create_assert_junit_reports_location
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_create_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_location.xml
    REQUIRED_SUBSTRING "tests/regressions/shared_fixture_manual_create_assert_skip.cpp:9"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_create_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_create_assert_location.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_setup_assert_junit_reports_reason
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_reason.xml
    REQUIRED_SUBSTRING "manual-setup-assert"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_setup_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_reason.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_setup_assert_junit_reports_blocked_outcome
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_mixed_outcome.xml
    REQUIRED_SUBSTRING "failures=\"0\" skipped=\"0\" errors=\"2\""
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_setup_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_mixed_outcome.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_setup_assert_junit_reports_blocked_element
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_failure_tag.xml
    REQUIRED_SUBSTRING "<error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'regressions::AssertingSetupFixture': fixture setup failed: ASSERT_TRUE  failed at tests/regressions/shared_fixture_manual_setup_assert_skip.cpp:13: manual-setup-assert\"/>"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_setup_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_failure_tag.xml)

gentest_add_run_and_check_file(
    NAME regression_shared_fixture_manual_setup_assert_junit_reports_location
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_assert_skip>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_location.xml
    REQUIRED_SUBSTRING "tests/regressions/shared_fixture_manual_setup_assert_skip.cpp:13"
    EXPECT_RC 1
    ARGS --run=regressions/shared_fixture_manual_setup_assert_skip/member_case --kind=test --junit=${CMAKE_CURRENT_BINARY_DIR}/shared_fixture_manual_setup_assert_location.xml)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_setup_throw_runs_teardown
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_setup_throw_skip>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_setup_throw_skip/member_case --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=manual-setup-teardown-ran")

gentest_add_check_counts(
    NAME regression_shared_fixture_runtime_registration_during_run_rejected
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_runtime_registration_during_run>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_runtime_registration_during_run/late_register --kind=test)

gentest_add_check_exit_code(
    NAME regression_shared_fixture_retry_after_failure
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_retry_after_failure>
    EXPECT_RC 0)

gentest_add_check_counts(
    NAME regression_runtime_case_snapshot_isolated
    PROG $<TARGET_FILE:gentest_regression_runtime_case_snapshot_isolated>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=regressions/runtime_case_snapshot_isolated/* --kind=test)

gentest_add_check_counts(
    NAME regression_shared_fixture_runtime_reentry_is_rejected
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_runtime_reentry_rejected>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_runtime_reentry_rejected/outer --kind=test)

gentest_add_check_counts(
    NAME regression_shared_fixture_suite_scope_descendant_lookup
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_suite_scope_descendant>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_suite_scope_descendant/member_case --kind=test)

gentest_add_check_counts(
    NAME regression_shared_fixture_suite_scope_most_specific_lookup
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_suite_scope_most_specific>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_suite_scope_most_specific/member_case --kind=test)

gentest_add_check_counts(
    NAME regression_shared_fixture_global_scope_most_specific_lookup
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_global_scope_most_specific>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=regressions/shared_fixture_global_scope_most_specific/member_case --kind=test)

gentest_add_check_death(
    NAME regression_shared_fixture_global_scope_prefix_collision_rejected
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_global_scope_prefix_collision>
    REQUIRED_SUBSTRING "fixture not registered"
    ARGS --run=regressions/shared_fixture_global_scope_prefix_collision/member_case --kind=test)

gentest_add_check_death(
    NAME regression_shared_fixture_suite_scope_prefix_collision_rejected
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_suite_scope_prefix_collision>
    REQUIRED_SUBSTRING "fixture not registered"
    ARGS --run=regressions/shared_fixture_suite_scope_prefix_collision/member_case --kind=test)

gentest_add_check_death(
    NAME regression_shared_fixture_manual_teardown_throw_exits_nonzero
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_teardown_throw_exit>
    REQUIRED_SUBSTRING "manual-teardown-throw"
    ARGS --run=regressions/shared_fixture_manual_teardown_throw_exit/smoke --kind=test)

gentest_add_check_death(
    NAME regression_shared_fixture_manual_teardown_assert_exits_nonzero
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_teardown_assert_exit>
    REQUIRED_SUBSTRING "manual-teardown-assert"
    ARGS --run=regressions/shared_fixture_manual_teardown_assert_exit/smoke --kind=test)

gentest_add_cmake_script_test(
    NAME regression_shared_fixture_manual_teardown_expect_throw_reports_both
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_teardown_expect_throw_exit>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=regressions/shared_fixture_manual_teardown_expect_throw_exit/smoke --kind=test
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=manual-teardown-expect-before-throw|std::exception: manual-teardown-throw-after-expect")

gentest_add_check_death(
    NAME regression_shared_fixture_manual_teardown_skip_exits_nonzero
    PROG $<TARGET_FILE:gentest_regression_shared_fixture_manual_teardown_skip_exit>
    REQUIRED_SUBSTRING "manual-teardown-skip"
    ARGS --run=regressions/shared_fixture_manual_teardown_skip_exit/smoke --kind=test)

gentest_add_cmake_script_test(
    NAME regression_time_unit_tables
    PROG $<TARGET_FILE:gentest_regression_time_unit_scaling>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckTimeUnitTables.cmake")

gentest_add_cmake_script_test(
    NAME regression_time_unit_ns_override
    PROG $<TARGET_FILE:gentest_regression_time_unit_scaling>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckTimeUnitNsOverride.cmake")

gentest_add_check_death(
    NAME regression_time_unit_invalid_value
    PROG $<TARGET_FILE:gentest_regression_time_unit_scaling>
    REQUIRED_SUBSTRING "error: --time-unit must be one of auto,ns"
    ARGS --time-unit=not-a-unit)

gentest_add_check_death(
    NAME regression_time_unit_duplicate_value
    PROG $<TARGET_FILE:gentest_regression_time_unit_scaling>
    REQUIRED_SUBSTRING "error: duplicate --time-unit"
    ARGS --time-unit=auto --time-unit=ns)
