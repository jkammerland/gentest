# Benchmarks: smoke checks for listing and suite table
gentest_add_check_contains(
    NAME benches_list_benches
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING benchmarks/string/concat_small
    ARGS --list-benches)

gentest_add_check_contains(
    NAME benches_table_smoke
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING benchmarks/fixture/free_suite_global
    ARGS
        --kind=bench
        --bench-table
        --run=benchmarks/fixture/free_suite_global
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0)

gentest_add_check_contains(
    NAME benches_items_per_call_codegen
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "| benchmarks/string/concat_small | 1 | 1 | 3 |"
    ARGS
        --kind=bench
        --run=benchmarks/string/concat_small
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --bench-max-total-time-s=0.01
        --report-format=markdown)

gentest_add_cmake_script_test(
    NAME benches_json_combined_machine_report
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ARGS
        --filter=benchmarks/fixture/free_suite_global*
        --kind=all
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --bench-max-total-time-s=0.01
        --jitter-bins=2
        --report-format=json
    DEFINES
        "EXPECT_RC=0"
        "EXPECT_REPORT=measured"
        "REQUIRED_STDOUT_SUBSTRING=\"id\":\"jitter.summary\""
        "FORBID_STDOUT_SUBSTRING=Summary:")

gentest_add_cmake_script_test(
    NAME benches_csv_combined_machine_report
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ARGS
        --filter=benchmarks/fixture/free_suite_global*
        --kind=all
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --bench-max-total-time-s=0.01
        --jitter-bins=2
        --report-format=csv
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_STDOUT_SUBSTRING=jitter,jitter.summary,0,items_per_call,number,1"
        "FORBID_STDOUT_SUBSTRING=Summary:")

gentest_add_cmake_script_test(
    NAME benches_csv_escaped_machine_report
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ARGS
        --run=benchmarks/escaping/csv,comma
        --kind=bench
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --bench-max-total-time-s=0.01
        --report-format=csv
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_STDOUT_SUBSTRING=\"benchmarks/escaping/csv,comma\""
        "FORBID_STDOUT_SUBSTRING=Summary:")

gentest_add_cmake_script_test(
    NAME benches_json_blocked_machine_report_stderr
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ENV_VARS GENTEST_BENCH_NULL_FIXTURE=1
    ARGS
        --run=benchmarks/fixture/null
        --kind=bench
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --report-format=json
    DEFINES
        "EXPECT_RC=1"
        "EXPECT_REPORT=bench"
        "EXPECT_ISSUES_MIN=1"
        "REQUIRED_STDERR_SUBSTRING=[ BLOCKED ]"
        "FORBID_STDOUT_SUBSTRING=[ BLOCKED ]")

gentest_add_cmake_script_test(
    NAME benches_csv_blocked_machine_report_stderr
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ENV_VARS GENTEST_BENCH_NULL_FIXTURE=1
    ARGS
        --run=benchmarks/fixture/null
        --kind=bench
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --report-format=csv
    DEFINES
        "EXPECT_RC=1"
        "EXPECT_ISSUES_MIN=1"
        "REQUIRED_STDOUT_SUBSTRING=message,string,BLOCKED:"
        "REQUIRED_STDERR_SUBSTRING=[ BLOCKED ]"
        "FORBID_STDOUT_SUBSTRING=[ BLOCKED ]")

gentest_add_cmake_script_test(
    NAME regression_bench_fail_fast_json_machine_report
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ARGS
        --run=regressions/bench_assert_should_fail
        --kind=bench
        --fail-fast
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --report-format=json
    DEFINES
        "EXPECT_RC=1"
        "EXPECT_REPORT=bench"
        "EXPECT_ISSUES_MIN=1"
        "REQUIRED_STDERR_SUBSTRING=benchmark call failed"
        "FORBID_STDOUT_SUBSTRING=Summary:")

gentest_add_cmake_script_test(
    NAME regression_bench_fail_fast_csv_machine_report
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ARGS
        --run=regressions/bench_assert_should_fail
        --kind=bench
        --fail-fast
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --report-format=csv
    DEFINES
        "EXPECT_RC=1"
        "EXPECT_ISSUES_MIN=1"
        "REQUIRED_STDERR_SUBSTRING=benchmark call failed"
        "FORBID_STDOUT_SUBSTRING=Summary:")

gentest_add_cmake_script_test(
    NAME regression_bench_setup_skip_json_machine_report
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ARGS
        --run=regressions/bench_setup_skip_should_not_fail
        --kind=bench
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --report-format=json
    DEFINES
        "EXPECT_RC=0"
        "EXPECT_REPORT=bench"
        "EXPECT_ISSUES_MIN=1"
        "REQUIRED_STDOUT_SUBSTRING=SKIP:"
        "REQUIRED_STDERR_SUBSTRING=[ SKIP ]"
        "FORBID_STDOUT_SUBSTRING=[ SKIP ]")

gentest_add_cmake_script_test(
    NAME regression_bench_setup_skip_csv_machine_report
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ARGS
        --run=regressions/bench_setup_skip_should_not_fail
        --kind=bench
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
        --report-format=csv
    DEFINES
        "EXPECT_RC=0"
        "EXPECT_ISSUES_MIN=1"
        "REQUIRED_STDOUT_SUBSTRING=measured,issues,0,message,string,SKIP:"
        "REQUIRED_STDERR_SUBSTRING=[ SKIP ]"
        "FORBID_STDOUT_SUBSTRING=[ SKIP ]")

gentest_add_check_death(
    NAME cli_report_format_machine_rejects_test_only_selection
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "requires a measured-only selection"
    ARGS --run=unit/arithmetic/sum --kind=test --report-format=json)

gentest_add_cmake_script_test(
    NAME cli_report_format_empty_bench_json
    PROG $<TARGET_FILE:gentest_unit_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ARGS --kind=bench --report-format=json
    DEFINES
        "EXPECT_RC=0"
        "EXPECT_REPORT=bench"
        "REQUIRED_STDOUT_SUBSTRING=\"id\":\"bench.summary\""
        "FORBID_STDOUT_SUBSTRING=Executed 0")

gentest_add_cmake_script_test(
    NAME cli_report_format_empty_bench_csv
    PROG $<TARGET_FILE:gentest_unit_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ARGS --kind=bench --report-format=csv
    DEFINES
        "EXPECT_RC=0"
        "ALLOW_HEADER_ONLY=1"
        "REQUIRED_STDOUT_SUBSTRING=report,table,row,field,type,value"
        "FORBID_STDOUT_SUBSTRING=Executed 0")

gentest_add_cmake_script_test(
    NAME cli_report_format_empty_jitter_json
    PROG $<TARGET_FILE:gentest_unit_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ARGS --kind=jitter --report-format=json
    DEFINES
        "EXPECT_RC=0"
        "EXPECT_REPORT=jitter"
        "REQUIRED_STDOUT_SUBSTRING=\"id\":\"jitter.summary\""
        "FORBID_STDOUT_SUBSTRING=Executed 0")

gentest_add_cmake_script_test(
    NAME cli_report_format_empty_jitter_csv
    PROG $<TARGET_FILE:gentest_unit_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredCsvReport.cmake"
    ARGS --kind=jitter --report-format=csv
    DEFINES
        "EXPECT_RC=0"
        "ALLOW_HEADER_ONLY=1"
        "REQUIRED_STDOUT_SUBSTRING=report,table,row,field,type,value"
        "FORBID_STDOUT_SUBSTRING=Executed 0")

gentest_add_cmake_script_test(
    NAME cli_report_format_death_excluded_bench_json
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredJsonReport.cmake"
    ARGS --filter=regressions/runtime_selection/death_bench --kind=bench --report-format=json
    DEFINES
        "EXPECT_RC=0"
        "EXPECT_REPORT=bench"
        "REQUIRED_STDOUT_SUBSTRING=\"id\":\"bench.summary\""
        "REQUIRED_STDERR_SUBSTRING=death test"
        "FORBID_STDOUT_SUBSTRING=Executed 0")

gentest_add_cmake_script_test(
    NAME cli_report_format_death_excluded_bench_json_replaces_junit
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckEmptyRunReplacesJunit.cmake"
    ARGS --filter=regressions/runtime_selection/death_bench --kind=bench --report-format=json
    DEFINES
        "REPORT_PATH=${CMAKE_CURRENT_BINARY_DIR}/death_excluded_bench_json/junit.xml")

gentest_add_check_contains(
    NAME benches_filter_space
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "benchmarks/spacing/lock_guard_small<"
    ARGS --filter benchmarks/spacing/* --kind=bench)

gentest_add_check_death(
    NAME benches_filter_no_match
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "benchmark filter matched 0 benchmarks"
    ARGS --filter=benchmarks/spacing/nope* --kind=bench)

gentest_add_check_death(
    NAME jitter_filter_no_match
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "jitter filter matched 0 jitter benchmarks"
    ARGS --filter=benchmarks/spacing/nope* --kind=jitter)

gentest_add_check_death(
    NAME benches_filter_missing_arg
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "error: --filter requires a value"
    ARGS --filter)

gentest_add_check_death(
    NAME benches_fixture_alloc_null
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "shared fixture unavailable for 'benchmarks::NullBenchFixture'"
    ENV_VARS GENTEST_BENCH_NULL_FIXTURE=1
    ARGS --run=benchmarks/fixture/null --kind=bench)

gentest_add_check_exit_code(
    NAME benches_fixture_free_suite_global
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    EXPECT_RC 0
    ARGS --run=benchmarks/fixture/free_suite_global --kind=bench)

gentest_add_check_death(
    NAME jitter_fixture_alloc_null
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING "shared fixture unavailable for 'benchmarks::NullJitterFixture'"
    ENV_VARS GENTEST_JITTER_NULL_FIXTURE=1
    ARGS --run=benchmarks/fixture/jitter_null --kind=jitter)

gentest_add_check_exit_code(
    NAME jitter_fixture_free_suite_global
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    EXPECT_RC 0
    ARGS --run=benchmarks/fixture/free_suite_global_jitter --kind=jitter)

# Jitter: histogram header and suite table header
gentest_add_check_contains(
    NAME jitter_hist_header
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING benchmarks/math/sin_jitter
    ARGS --list)

gentest_add_check_contains(
    NAME jitter_suite_table_smoke
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    REQUIRED_SUBSTRING benchmarks/math/sin_jitter
    ARGS --list)

gentest_add_run_and_check_file(
    NAME regression_bench_only_junit_generation
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_only_junit.xml
    REQUIRED_SUBSTRING "tests=\"1\""
    EXPECT_RC 0
    ARGS --run=benchmarks/fixture/free_suite_global --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_only_junit.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_only_junit_generation
    PROG $<TARGET_FILE:gentest_benchmarks_tests>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_only_junit.xml
    REQUIRED_SUBSTRING "tests=\"1\""
    EXPECT_RC 0
    ARGS --run=benchmarks/fixture/free_suite_global_jitter --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_only_junit.xml)

gentest_add_run_and_check_file(
    NAME regression_bench_failure_junit_generation
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/bench_failure_junit.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/bench_assert_should_fail --kind=bench --junit=${CMAKE_CURRENT_BINARY_DIR}/bench_failure_junit.xml)

gentest_add_run_and_check_file(
    NAME regression_jitter_failure_junit_generation
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/jitter_failure_junit.xml
    REQUIRED_SUBSTRING "failures=\"1\""
    EXPECT_RC 1
    ARGS --run=regressions/jitter_assert_should_fail --kind=jitter --junit=${CMAKE_CURRENT_BINARY_DIR}/jitter_failure_junit.xml)

gentest_add_check_death(
    NAME regression_bench_unknown_exception_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "benchmark call failed for regressions/bench_unknown_exception_should_fail: unknown exception"
    ARGS --run=regressions/bench_unknown_exception_should_fail --kind=bench)

gentest_add_check_death(
    NAME regression_jitter_unknown_exception_failure_propagates
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    REQUIRED_SUBSTRING "jitter call failed for regressions/jitter_unknown_exception_should_fail: unknown exception"
    ARGS --run=regressions/jitter_unknown_exception_should_fail --kind=jitter)

gentest_add_cmake_script_test(
    NAME regression_bench_warmup_assert_stops_before_measurement
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/bench_warmup_assert_should_stop_before_measurement
        --kind=bench
        --bench-warmup=1
        --bench-epochs=1
        --bench-min-total-time-s=0
        --bench-min-epoch-time-s=0
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=warmup benchmark assertion failure"
        "FORBID_SUBSTRING=regression marker: benchmark continued after warmup failure")

gentest_add_cmake_script_test(
    NAME regression_jitter_warmup_assert_stops_before_measurement
    PROG $<TARGET_FILE:gentest_regression_bench_assert>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/jitter_warmup_assert_should_stop_before_measurement
        --kind=jitter
        --bench-warmup=1
        --bench-epochs=1
        --bench-min-total-time-s=0
        --bench-min-epoch-time-s=0
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=warmup jitter assertion failure"
        "FORBID_SUBSTRING=regression marker: jitter continued after warmup failure")

gentest_add_cmake_script_test(
    NAME regression_outcome_consistency_matrix
    PROG $<TARGET_FILE:gentest_unit_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckOutcomeConsistencyMatrix.cmake"
    DEFINES
        "PROG_UNIT=$<TARGET_FILE:gentest_unit_tests>"
        "PROG_OUTCOMES=$<TARGET_FILE:gentest_outcomes_tests>"
        "PROG_INFRA_TEST=$<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>"
        "PROG_INFRA_MEASURED=$<TARGET_FILE:gentest_regression_member_shared_fixture_setup_skip_bench_jitter>"
        "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/outcome_consistency_matrix")

gentest_add_check_death(
    NAME cli_unknown_option
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: unknown option"
    ARGS --this-option-does-not-exist)

gentest_add_check_death(
    NAME cli_unknown_option_hard_fail
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: unknown option '--this-option-does-not-exist'"
    ARGS --run=unit/arithmetic/sum --this-option-does-not-exist)

gentest_add_check_death(
    NAME cli_removed_run_test
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: --run-test was removed; use --run"
    ARGS --run-test=unit/arithmetic/sum)

gentest_add_check_contains(
    NAME cli_kind_filter_zero_bench
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "Executed 0 benchmark(s)."
    ARGS --kind=bench)

gentest_add_check_death(
    NAME regression_cli_kind_mismatch_diagnostics
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "Case 'unit/arithmetic/sum' does not match --kind=bench"
    ARGS --run=unit/arithmetic/sum --kind=bench)

gentest_add_check_death(
    NAME regression_cli_suffix_ambiguity_diagnostics
    PROG $<TARGET_FILE:gentest_regression_cli_suffix_ambiguity>
    REQUIRED_SUBSTRING "Case name is ambiguous: common_leaf"
    ARGS --run=common_leaf --kind=test)

gentest_add_check_death(
    NAME regression_cli_suffix_ambiguity_lists_alpha
    PROG $<TARGET_FILE:gentest_regression_cli_suffix_ambiguity>
    REQUIRED_SUBSTRING "regressions/ambiguity/alpha/common_leaf"
    ARGS --run=common_leaf --kind=test)

gentest_add_check_death(
    NAME regression_cli_suffix_ambiguity_lists_beta
    PROG $<TARGET_FILE:gentest_regression_cli_suffix_ambiguity>
    REQUIRED_SUBSTRING "regressions/ambiguity/beta/common_leaf"
    ARGS --run=common_leaf --kind=test)

gentest_add_check_death(
    NAME cli_bench_table_invalid_kind
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: --bench-table requires --kind=bench or --kind=all"
    ARGS --bench-table --kind=jitter)

gentest_add_check_death(
    NAME cli_report_format_invalid_value
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: --report-format must be one of table,markdown,csv,json"
    ARGS --report-format=xml)

gentest_add_check_death(
    NAME cli_report_format_duplicate
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: duplicate --report-format"
    ARGS --report-format=table --report-format=markdown)

gentest_add_check_death(
    NAME cli_report_format_machine_rejects_mixed_test_measured_selection
    PROG $<TARGET_FILE:gentest_regression_runtime_selection>
    REQUIRED_SUBSTRING "requires a measured-only selection"
    ARGS --filter=* --report-format=json)

gentest_add_check_death(
    NAME cli_async_log_tail_duplicate
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: duplicate --async-log-tail"
    ARGS --async-log-tail=1 --async-log-tail=2)

gentest_add_check_death(
    NAME cli_async_log_tail_missing_value
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: --async-log-tail requires a value"
    ARGS --async-log-tail)

gentest_add_check_death(
    NAME cli_async_log_tail_non_numeric
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "error: --async-log-tail must be a non-negative decimal integer"
    ARGS --async-log-tail=abc)
