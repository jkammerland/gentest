target_sources(gentest_regression_runtime_reporting PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_github_annotation_source.cpp)

gentest_add_cmake_script_test(
    NAME regression_measured_bench_github_annotation_source_and_count
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/runtime_reporting/measured_bench_github_annotation
        --kind=bench
        --github-annotations
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=::error file=tests/regressions/measured_github_annotation_source.cpp,line=|,title=regressions/runtime_reporting/measured_bench_github_annotation::"
        "EXPECT_COUNT_SUBSTRING=::error "
        "EXPECT_COUNT=1"
        "FORBID_SUBSTRING=::error file=registration-only/measured_case.cpp")

gentest_add_cmake_script_test(
    NAME regression_measured_jitter_github_annotation_source_and_count
    PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --run=regressions/runtime_reporting/measured_jitter_github_annotation
        --kind=jitter
        --github-annotations
        --bench-epochs=1
        --bench-warmup=0
        --bench-min-epoch-time-s=0
        --bench-min-total-time-s=0
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=::error file=tests/regressions/measured_github_annotation_source.cpp,line=|,title=regressions/runtime_reporting/measured_jitter_github_annotation::"
        "EXPECT_COUNT_SUBSTRING=::error "
        "EXPECT_COUNT=1"
        "FORBID_SUBSTRING=::error file=registration-only/measured_case.cpp")

gentest_add_manual_regression(
    TARGET gentest_regression_measured_report_coverage
    SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/measured_report_coverage.cpp)

gentest_add_check_exit_code(
    NAME regression_measured_report_coverage
    PROG $<TARGET_FILE:gentest_regression_measured_report_coverage>
    EXPECT_RC 0)

# The JSON encoder shared by every report writer, against a byte-by-byte reference.
gentest_add_manual_regression(
    TARGET gentest_regression_json_encoding
    SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/json_encoding.cpp)
gentest_add_check_exit_code(
    NAME regression_json_encoding
    PROG $<TARGET_FILE:gentest_regression_json_encoding>
    EXPECT_RC 0)
set_tests_properties(regression_json_encoding PROPERTIES LABELS "reporting")

gentest_add_manual_regression(
    TARGET gentest_regression_runner_selection_reports
    SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/runner_selection_reports.cpp)

gentest_add_check_exit_code(
    NAME regression_selection_wildcard_literal_star
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS wildcard-literal-star)

gentest_add_check_exit_code(
    NAME regression_selection_wildcard_utf8
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS wildcard-utf8)

gentest_add_check_exit_code(
    NAME regression_measured_calibration_cap
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS calibration-cap)

gentest_add_check_exit_code(
    NAME regression_measured_calibration_slow_first_call
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS calibration-slow-first-call)

gentest_add_check_exit_code(
    NAME regression_measured_clock_read_estimate
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS clock-read)

gentest_add_check_exit_code(
    NAME regression_replay_powershell_quote_delimiters
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS replay-quoting)

gentest_add_check_exit_code(
    NAME regression_failure_path_trim_component_boundary
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS failure-path-trim)

gentest_add_check_exit_code(
    NAME regression_measured_death_marker_body_start
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS measured-death-marker ${CMAKE_CURRENT_BINARY_DIR}/regression_measured_death_marker)

gentest_add_check_exit_code(
    NAME regression_junit_blocked_error_and_decimal_time
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS junit-report ${CMAKE_CURRENT_BINARY_DIR}/regression_junit_blocked_error)

if(GENTEST_ENABLE_ALLURE_TESTS)
    gentest_add_check_exit_code(
        NAME regression_allure_blocked_utf8_keeps_other_files
        PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
        EXPECT_RC 0
        ARGS allure-report ${CMAKE_CURRENT_BINARY_DIR}/regression_allure_blocked_utf8_stale)
    set_tests_properties(regression_allure_blocked_utf8_keeps_other_files PROPERTIES LABELS "allure")
endif()

gentest_add_check_exit_code(
    NAME regression_junit_early_exit_replaces_stale_report
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS stale-junit ${CMAKE_CURRENT_BINARY_DIR}/regression_junit_early_exit)

gentest_add_manual_regression(
    TARGET gentest_regression_async_status_renderer
    SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/async_status_renderer.cpp)

gentest_add_check_exit_code(
    NAME regression_async_status_renderer
    PROG $<TARGET_FILE:gentest_regression_async_status_renderer>
    EXPECT_RC 0)

add_executable(gentest_regression_async_status_renderer_noop_termcolor
    ${CMAKE_CURRENT_SOURCE_DIR}/regressions/async_status_renderer_noop_termcolor.cpp)
target_compile_features(gentest_regression_async_status_renderer_noop_termcolor PRIVATE cxx_std_20)
target_include_directories(gentest_regression_async_status_renderer_noop_termcolor PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${PROJECT_SOURCE_DIR}/third_party/include
    ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(gentest_regression_async_status_renderer_noop_termcolor PRIVATE gentest::fmt_dependency)

gentest_add_check_exit_code(
    NAME regression_async_status_renderer_noop_termcolor
    PROG $<TARGET_FILE:gentest_regression_async_status_renderer_noop_termcolor>
    EXPECT_RC 0)

# CLI checks for VSCode integration
gentest_add_check_contains(NAME unit_help PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING gentest ARGS --help)
gentest_add_check_contains(NAME unit_help_version PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "gentest v${PROJECT_VERSION}" ARGS --help)
gentest_add_check_contains(NAME unit_help_time_unit PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "--time-unit=<mode>" ARGS --help)
gentest_add_check_contains(NAME unit_help_report_format PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "--report-format=<mode>" ARGS --help)
gentest_add_check_contains(NAME unit_help_async_log_tail PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "--async-log-tail=N" ARGS --help)
gentest_add_check_contains(NAME unit_help_list_json PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "--list-json" ARGS --help)
gentest_add_check_contains(NAME unit_list_contains_attr_close_marker_name_prefix PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "unit/attributes/close_marker_in_string_" ARGS --list-tests)
gentest_add_check_contains(NAME unit_list_tags_fast PROG $<TARGET_FILE:gentest_unit_tests> REQUIRED_SUBSTRING "tags=fast" ARGS --list)
gentest_add_check_contains(
    NAME unit_list_tags_requires_shape
    PROG $<TARGET_FILE:gentest_unit_tests>
    REQUIRED_SUBSTRING "strings/concatenate [gentest:tags=slow;requires=#42]"
    ARGS --list)
gentest_add_check_contains(
    NAME integration_list_declared_metadata
    PROG $<TARGET_FILE:gentest_integration_tests>
    REQUIRED_SUBSTRING "errors/recover [gentest:requires=BUG-123;owner=team-runtime]"
    ARGS --list)
gentest_add_cmake_script_test(
    NAME integration_list_json_inventory
    PROG $<TARGET_FILE:gentest_integration_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckJsonInventory.cmake")
gentest_add_check_contains(
    NAME integration_list_skip_shape
    PROG $<TARGET_FILE:gentest_integration_tests>
    REQUIRED_SUBSTRING "errors/throw [gentest:tags=windows;skip=unstable]"
    ARGS --list)

gentest_add_check_counts(
    NAME run_test_exact
    PROG $<TARGET_FILE:gentest_unit_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=unit/arithmetic/sum)

gentest_add_check_counts(
    NAME run_test_default_name_free
    PROG $<TARGET_FILE:gentest_unit_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=unit/default_name_free)

gentest_add_check_counts(
    NAME run_test_default_name_member
    PROG $<TARGET_FILE:gentest_unit_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=unit/DefaultNameFixture/default_name_member)

gentest_add_check_exit_code(
    NAME run_test_not_found
    PROG $<TARGET_FILE:gentest_unit_tests>
    EXPECT_RC 3
    ARGS --run=does/not/exist)

gentest_add_check_counts(
    NAME filter_single
    PROG $<TARGET_FILE:gentest_unit_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --filter=*strings*)

# JUnit XML smoke test: generate and validate basic content
gentest_add_check_file_contains(
    NAME junit_smoke_unit
    PROG $<TARGET_FILE:gentest_unit_tests>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/junit_unit.xml
    REQUIRED_SUBSTRING <testsuite
    ARGS --junit=${CMAKE_CURRENT_BINARY_DIR}/junit_unit.xml)

gentest_add_check_file_contains(
    NAME junit_properties_unit
    PROG $<TARGET_FILE:gentest_unit_tests>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/junit_unit_props.xml
    REQUIRED_SUBSTRING "<property name=\"requirement\" value=\"#42\""
    ARGS --junit=${CMAKE_CURRENT_BINARY_DIR}/junit_unit_props.xml)

gentest_add_check_counts(NAME repeat_unit_twice PROG $<TARGET_FILE:gentest_unit_tests> PASS 42 FAIL 0 SKIP 0 ARGS --repeat=2)

gentest_add_check_counts(NAME failing_fail_fast PROG $<TARGET_FILE:gentest_failing_tests> PASS 0 FAIL 1 SKIP 0 ARGS --fail-fast)

gentest_add_check_contains(
    NAME shuffle_seed_print
    PROG $<TARGET_FILE:gentest_fixtures_tests>
    REQUIRED_SUBSTRING "Shuffle seed: 42"
    ARGS
        --run=fixtures/free/basic
        --shuffle
        --seed
        42)

gentest_add_check_exit_code(
    NAME fixtures_raw_pointer_polymorphic_exact_repeat
    PROG $<TARGET_FILE:gentest_fixtures_tests>
    EXPECT_RC 0
    ARGS --run=fixtures/free/raw_pointer_polymorphic_b_after_first --kind=test --repeat=2)

gentest_add_check_counts(
    NAME regression_fixture_group_shuffle_invariants
    PROG $<TARGET_FILE:gentest_regression_fixture_group_shuffle_invariants>
    PASS 10
    FAIL 0
    SKIP 0
    ARGS
        --kind=test
        --shuffle
        --seed
        1337)

if(GENTEST_ENABLE_ALLURE_TESTS)
    # Check the configured writers so new report tests cannot silently share files.
    add_test(NAME allure_output_isolation
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_allure_output_isolation.py
            --ctest ${CMAKE_CTEST_COMMAND} --build-dir ${CMAKE_BINARY_DIR} "--config=$<CONFIG>")
    set_tests_properties(allure_output_isolation PROPERTIES LABELS "allure;scripts")

    # Allure results smoke: single test writes a result file with passed status
    gentest_add_check_file_contains(
        NAME allure_smoke_single
        PROG $<TARGET_FILE:gentest_unit_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_unit_single/*-0-result.json
        REQUIRED_SUBSTRING "\"status\":\"passed\""
        ARGS
            --run=unit/arithmetic/sum
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_unit_single)
    set_tests_properties(allure_smoke_single PROPERTIES LABELS "allure")

    # Results follow the Allure 2 result model: identifiers, timestamps, labels, and
    # a historyId that links a case's results across runs.
    gentest_add_python_program_test(NAME allure_result_model
        PROG gentest_selection_tests
        SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_allure_result_model.py
        ARGS ${CMAKE_CURRENT_BINARY_DIR}/allure_result_model)
    set_tests_properties(allure_result_model PROPERTIES LABELS "allure;reporting")

    gentest_add_cmake_script_test(
        NAME allure_blocked_shared_fixture_label
        PROG $<TARGET_FILE:gentest_regression_shared_fixture_setup_skip>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAllureBlockedOutcome.cmake"
        ARGS
            --run=regressions/shared_setup_skip/suite_free
            --kind=test
        DEFINES
            "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/allure_blocked_shared_fixture"
            "EXPECT_RC=1"
            "EXPECTED_REASON=shared fixture unavailable for 'regressions::shared_setup_skip::NullSuiteFx': fixture allocation returned null")
    set_tests_properties(allure_blocked_shared_fixture_label PROPERTIES LABELS "allure")

    # Allure logs attachment: failing tests should create a logs attachment.
    gentest_add_run_and_check_file(
        NAME allure_logs_attachment
        PROG $<TARGET_FILE:gentest_failing_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_logs_json/*-0-result.json
        REQUIRED_SUBSTRING "-0-logs-attachment.txt"
        EXPECT_RC 1
        ARGS
            --run=failing/logging/attachment
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_logs_json)
    set_tests_properties(allure_logs_attachment PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_logs_attachment_has_plain_text_type
        PROG $<TARGET_FILE:gentest_failing_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_logs_typed/*-0-result.json
        REQUIRED_SUBSTRING "-0-logs-attachment.txt\",\"type\":\"text/plain\""
        EXPECT_RC 1
        ARGS
            --run=failing/logging/attachment
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_logs_typed)
    set_tests_properties(allure_logs_attachment_has_plain_text_type PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_logs_attachment_file
        PROG $<TARGET_FILE:gentest_failing_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_logs_file/*-0-logs-attachment.txt
        REQUIRED_SUBSTRING "hello from log"
        EXPECT_RC 1
        ARGS
            --run=failing/logging/attachment
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_logs_file)
    set_tests_properties(allure_logs_attachment_file PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_bench_metrics_attachment_json
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_bench_metrics_json/*-0-result.json
        REQUIRED_SUBSTRING "-0-metrics-attachment.tsv\",\"type\":\"text/tab-separated-values\""
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sqrt
            --kind=bench
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_metrics_json)
    set_tests_properties(allure_bench_metrics_attachment_json PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_bench_metrics_attachment_file
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_bench_metrics_file/*-0-metrics-attachment.tsv
        REQUIRED_SUBSTRING "metric\tvalue\nname\tbenchmarks/math/sqrt"
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sqrt
            --kind=bench
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_metrics_file)
    set_tests_properties(allure_bench_metrics_attachment_file PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_bench_plot_attachment_json
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_bench_plot_json/*-0-result.json
        REQUIRED_SUBSTRING "-0-summary-plot-attachment.svg\",\"type\":\"image/svg+xml\""
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sqrt
            --kind=bench
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_plot_json)
    set_tests_properties(allure_bench_plot_attachment_json PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_bench_plot_attachment_file
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_bench_plot_file/*-0-summary-plot-attachment.svg
        REQUIRED_SUBSTRING "<svg"
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sqrt
            --kind=bench
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_bench_plot_file)
    set_tests_properties(allure_bench_plot_attachment_file PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_histogram_attachment_json
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_histogram_json/*-0-result.json
        REQUIRED_SUBSTRING "-0-histogram-attachment.tsv\",\"type\":\"text/tab-separated-values\""
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_histogram_json)
    set_tests_properties(allure_jitter_histogram_attachment_json PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_histogram_attachment_file
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_histogram_file/*-0-histogram-attachment.tsv
        REQUIRED_SUBSTRING "bin\trange_lo_ns\trange_hi_ns\tinclusive_hi\tcount\tpercent\tcumulative_percent\n1\t"
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_histogram_file)
    set_tests_properties(allure_jitter_histogram_attachment_file PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_plot_attachment_json
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_plot_json/*-0-result.json
        REQUIRED_SUBSTRING "-0-histogram-plot-attachment.svg\",\"type\":\"image/svg+xml\""
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_plot_json)
    set_tests_properties(allure_jitter_plot_attachment_json PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_plot_attachment_file
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_plot_file/*-0-histogram-plot-attachment.svg
        REQUIRED_SUBSTRING "<svg"
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_plot_file)
    set_tests_properties(allure_jitter_plot_attachment_file PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_samples_attachment_json
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_samples_json/*-0-result.json
        REQUIRED_SUBSTRING "-0-samples-attachment.json\",\"type\":\"application/json\""
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_samples_json)
    set_tests_properties(allure_jitter_samples_attachment_json PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_samples_attachment_file
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_samples_file/*-0-samples-attachment.json
        REQUIRED_SUBSTRING "\"sample_count\":"
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_samples_file)
    set_tests_properties(allure_jitter_samples_attachment_file PROPERTIES LABELS "allure")

    gentest_add_run_and_check_file(
        NAME allure_jitter_samples_attachment_schema
        PROG $<TARGET_FILE:gentest_benchmarks_tests>
        FILE ${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_samples_schema/*-0-samples-attachment.json
        REQUIRED_SUBSTRING "\"samples_ns\":"
        EXPECT_RC 0
        ARGS
            --run=benchmarks/math/sin_jitter
            --kind=jitter
            --bench-min-epoch-time-s=0.0001
            --bench-epochs=1
            --bench-warmup=0
            --bench-max-total-time-s=0.005
            --jitter-bins=4
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_jitter_samples_schema)
    set_tests_properties(allure_jitter_samples_attachment_schema PROPERTIES LABELS "allure")

    gentest_add_cmake_script_test(
        NAME regression_allure_directory_failure_reports_infra
        PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAllureDirFailure.cmake"
        ARGS
            --run=regressions/runtime_reporting/pass_for_junit_io_visibility
            --kind=test
        DEFINES
            "OUT_PATH=${CMAKE_CURRENT_BINARY_DIR}/allure_dir_failure/output.json"
            "REQUIRED_SUBSTRING=failed to prepare Allure report directory:")
    set_tests_properties(regression_allure_directory_failure_reports_infra PROPERTIES LABELS "allure")

    gentest_add_cmake_script_test(
        NAME regression_allure_directory_failure_keeps_junit_in_sync
        PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAllureJunitParity.cmake"
        ARGS
            --run=regressions/runtime_reporting/pass_for_junit_io_visibility
            --kind=test
        DEFINES
            "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/allure_junit_parity"
            "JUNIT_PATH=${CMAKE_CURRENT_BINARY_DIR}/allure_junit_parity/result.xml"
            "REQUIRED_SUBSTRING=failed to prepare Allure report directory:"
            "EXPECT_CASE_NAME=regressions/runtime_reporting/pass_for_junit_io_visibility"
            "EXPECT_JUNIT_COUNTS=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"1\"")
    set_tests_properties(regression_allure_directory_failure_keeps_junit_in_sync PROPERTIES LABELS "allure")

    # /proc exists but takes no new files: each Allure result fails to open, and JUnit,
    # written afterwards, reports it.
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND IS_DIRECTORY "/proc")
        gentest_add_cmake_script_test(
            NAME regression_allure_result_write_failure_keeps_junit_in_sync
            PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
            SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAllureJunitParity.cmake"
            ARGS
                --run=regressions/runtime_reporting/pass_for_junit_io_visibility
                --kind=test
            DEFINES
                "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/allure_result_write_parity"
                "ALLURE_DIR=/proc"
                "JUNIT_PATH=${CMAKE_CURRENT_BINARY_DIR}/allure_result_write_parity/result.xml"
                "REQUIRED_SUBSTRING=failed to open Allure result: /proc/"
                "EXPECT_CASE_NAME=regressions/runtime_reporting/pass_for_junit_io_visibility"
                "EXPECT_JUNIT_COUNTS=tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"1\"")
        set_tests_properties(regression_allure_result_write_failure_keeps_junit_in_sync PROPERTIES LABELS "allure")
    endif()

    gentest_add_cmake_script_test(
        NAME regression_junit_open_failure_keeps_allure_in_sync
        PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckJunitAllureParity.cmake"
        ARGS
            --run=regressions/runtime_reporting/pass_for_junit_io_visibility
            --kind=test
        DEFINES
            "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/junit_allure_parity"
            "JUNIT_PATH=${CMAKE_CURRENT_BINARY_DIR}/junit_allure_parity/junit-as-directory"
            "REQUIRED_SUBSTRING=failed to open JUnit report:"
            "EXPECT_CASE_NAME=regressions/runtime_reporting/pass_for_junit_io_visibility"
            "EXPECT_RESULT_COUNT=2")
    set_tests_properties(regression_junit_open_failure_keeps_allure_in_sync PROPERTIES LABELS "allure")

    if(UNIX AND EXISTS "/dev/full")
        gentest_add_cmake_script_test(
            NAME regression_junit_write_failure_keeps_allure_in_sync
            PROG $<TARGET_FILE:gentest_regression_runtime_reporting>
            SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckJunitAllureParity.cmake"
            ARGS
                --run=regressions/runtime_reporting/pass_for_junit_io_visibility
                --kind=test
            DEFINES
                "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/junit_allure_write_parity"
                "JUNIT_PATH=/dev/full"
                "PREPARE_JUNIT_AS_DIRECTORY=OFF"
                "REQUIRED_SUBSTRING=failed to write JUnit report:"
                "EXPECT_CASE_NAME=regressions/runtime_reporting/pass_for_junit_io_visibility"
                "EXPECT_RESULT_COUNT=2")
        set_tests_properties(regression_junit_write_failure_keeps_allure_in_sync PROPERTIES LABELS "allure")
    endif()

    gentest_add_cmake_script_test(
        NAME regression_allure_runner_infra_failure_parity
        PROG $<TARGET_FILE:gentest_regression_shared_fixture_duplicate_registration>
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAllureRunnerInfraParity.cmake"
        ARGS
            --run=regressions/shared_fixture_duplicate_registration/smoke
            --kind=test
            --allure-dir=${CMAKE_CURRENT_BINARY_DIR}/allure_runner_infra
        DEFINES
            "OUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/allure_runner_infra"
            "EXPECT_RC=1"
            "PASS_CASE_NAME=regressions/shared_fixture_duplicate_registration/smoke"
            "INFRA_SUBSTRING=registered multiple times with conflicting callbacks")
    set_tests_properties(regression_allure_runner_infra_failure_parity PROPERTIES LABELS "allure")

    gentest_add_check_exit_code(
        NAME regression_allure_attachment_name_collision
        PROG $<TARGET_FILE:gentest_regression_reporting_attachment_collision>
        EXPECT_RC 0
        ARGS ${CMAKE_CURRENT_BINARY_DIR}/allure_attachment_name_collision)
    set_tests_properties(regression_allure_attachment_name_collision PROPERTIES LABELS "allure")
endif()

gentest_add_cmake_script_test(
    NAME helper_check_file_contains_rejects_stale_output
    PROG ${CMAKE_COMMAND}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContainsRejectsStale.cmake"
    DEFINES
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/cmake_stale_file_contains")

gentest_add_cmake_script_test(
    NAME helper_allure_runner_infra_parity_rejects_stale_output
    PROG ${CMAKE_COMMAND}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAllureRunnerInfraParityRejectsStale.cmake"
    DEFINES
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "BINARY_DIR=${CMAKE_CURRENT_BINARY_DIR}/cmake_stale_allure")

gentest_add_cmake_script_test(
    NAME gentest_cdash_experimental_dry_run
    PROG ${CMAKE_CTEST_COMMAND}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCdashExperimentalDryRun.cmake"
    DEFINES
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "BINARY_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cmake_cdash_dry_run")

gentest_add_cmake_script_test(
    NAME gentest_cdash_experimental_live_smoke
    PROG ${CMAKE_CTEST_COMMAND}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCdashExperimentalLive.cmake"
    DEFINES
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "HOST_CODEGEN=${_gentest_codegen_prog}"
        "BINARY_ROOT=${CMAKE_CURRENT_BINARY_DIR}/cmake_cdash_live"
        "C_COMPILER=${CMAKE_C_COMPILER}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "CXX_COMPILER_CLANG_SCAN_DEPS=${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}"
        "TOOLCHAIN_FILE=${CMAKE_TOOLCHAIN_FILE}"
        "LLVM_DIR=${LLVM_DIR}"
        "Clang_DIR=${Clang_DIR}")

# Capture JUnit artifact example: unit suite emits JUnit; this smoke ensures the file is generated in build tree
gentest_add_check_file_contains(
    NAME junit_artifact_example
    PROG $<TARGET_FILE:gentest_integration_tests>
    FILE ${CMAKE_CURRENT_BINARY_DIR}/junit_integration.xml
    REQUIRED_SUBSTRING <testsuite
    ARGS --junit=${CMAKE_CURRENT_BINARY_DIR}/junit_integration.xml)
