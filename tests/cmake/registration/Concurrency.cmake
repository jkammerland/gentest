# Focused checks: ensure pass-only selection passes, and failing selection returns non-zero
set(_gentest_concurrency_count_checks
    "concurrency_pass_single|1|0|0|concurrency_tests/child_log_pass"
    "concurrency_pass_throw_single|1|0|0|concurrency_tests/child_reports_exception_pass"
    "concurrency_multi_pass_single|1|0|0|concurrency_tests/multi_adopt_log_pass"
    "concurrency_mock_dispatch_single|1|0|0|concurrency_tests/mock_adopt_dispatch")

foreach(_gentest_check IN LISTS _gentest_concurrency_count_checks)
    string(REPLACE "|" ";" _gentest_fields "${_gentest_check}")
    list(GET _gentest_fields 0 _gentest_name)
    list(GET _gentest_fields 1 _gentest_pass)
    list(GET _gentest_fields 2 _gentest_fail)
    list(GET _gentest_fields 3 _gentest_skip)
    list(GET _gentest_fields 4 _gentest_run)

    gentest_add_check_counts(
        NAME ${_gentest_name}
        PROG $<TARGET_FILE:${PROJECT_NAME}_concurrency_tests>
        PASS ${_gentest_pass}
        FAIL ${_gentest_fail}
        SKIP ${_gentest_skip}
        ARGS --run=${_gentest_run})
endforeach()
unset(_gentest_concurrency_count_checks)
unset(_gentest_check)
unset(_gentest_fields)
unset(_gentest_name)
unset(_gentest_pass)
unset(_gentest_fail)
unset(_gentest_skip)
unset(_gentest_run)

set(_gentest_concurrency_death_checks
    "concurrency_fail_single_death|concurrency_tests/child_expect_fail|gentest: fatal: assertion/expectation called without an active test context."
    "concurrency_skip_no_context_death|concurrency_tests/child_skip_no_context|gentest: fatal: skip called without an active test context."
    "concurrency_xfail_no_context_death|concurrency_tests/child_xfail_no_context|gentest: fatal: xfail called without an active test context."
    "concurrency_multi_noadopt_death|concurrency_tests/no_adopt_expect_death_multi|gentest: fatal: assertion/expectation called without an active test context.")

foreach(_gentest_check IN LISTS _gentest_concurrency_death_checks)
    string(REPLACE "|" ";" _gentest_fields "${_gentest_check}")
    list(GET _gentest_fields 0 _gentest_name)
    list(GET _gentest_fields 1 _gentest_run)
    list(GET _gentest_fields 2 _gentest_required_substring)

    gentest_add_check_death(
        NAME ${_gentest_name}
        PROG ${PROJECT_NAME}_concurrency_tests
        REQUIRED_SUBSTRINGS
            "${_gentest_required_substring}"
            "Did you forget to set the current context in this thread/coroutine?"
        ARGS --run=${_gentest_run})
endforeach()
unset(_gentest_concurrency_death_checks)
unset(_gentest_check)
unset(_gentest_fields)
unset(_gentest_name)
unset(_gentest_required_substring)
unset(_gentest_run)

set(_gentest_adopted_context_death_checks
    "concurrency_adopted_expect_pass_death|concurrency_tests/adopted_expect_pass_death|assertion/expectation called"
    "concurrency_adopted_fmt_expect_pass_death|concurrency_tests/adopted_fmt_expect_pass_death|assertion/expectation called"
    "concurrency_adopted_expect_fail_death|concurrency_tests/adopted_expect_fail_death|assertion/expectation called"
    "concurrency_adopted_assert_death|concurrency_tests/adopted_assert_death|assertion/expectation called"
    "concurrency_adopted_expect_throw_death|concurrency_tests/adopted_expect_throw_death|assertion/expectation called"
    "concurrency_adopted_fail_death|concurrency_tests/adopted_fail_death|fail called"
    "concurrency_adopted_skip_death|concurrency_tests/adopted_skip_death|skip called"
    "concurrency_adopted_xfail_death|concurrency_tests/adopted_xfail_death|xfail called"
    "concurrency_adopted_mock_expectation_death|concurrency_tests/adopted_mock_expectation_death|mock expectation configured"
    "concurrency_adopted_mock_mode_death|concurrency_tests/adopted_mock_mode_death|mock mode configured"
    "concurrency_adopted_mock_handle_mutation_death|concurrency_tests/adopted_mock_handle_mutation_death|mock expectation configured"
    "concurrency_adopted_mock_closed_context_death|concurrency_tests/adopted_mock_closed_context_death|mock mode configured"
    "concurrency_adopted_mock_unexpected_call_death|concurrency_tests/adopted_mock_unexpected_call_death|assertion/expectation recorded"
    "concurrency_stop_callback_expect_death|concurrency_tests/stop_callback_expect_death|assertion/expectation called")

foreach(_gentest_check IN LISTS _gentest_adopted_context_death_checks)
    string(REPLACE "|" ";" _gentest_fields "${_gentest_check}")
    list(GET _gentest_fields 0 _gentest_name)
    list(GET _gentest_fields 1 _gentest_run)
    list(GET _gentest_fields 2 _gentest_operation)

    gentest_add_check_death(
        NAME ${_gentest_name}
        PROG ${PROJECT_NAME}_concurrency_tests
        REQUIRED_SUBSTRINGS
            "gentest: fatal: ${_gentest_operation} from a worker context."
            "Send the result back to the test and check it there."
        ARGS --run=${_gentest_run})
endforeach()
unset(_gentest_adopted_context_death_checks)
unset(_gentest_check)
unset(_gentest_fields)
unset(_gentest_name)
unset(_gentest_operation)
unset(_gentest_run)

gentest_add_check_counts(
    NAME async_batch_cooperative
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/batch/* --kind=test)

gentest_add_check_counts(
    NAME async_batch_repeat
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 4
    FAIL 0
    SKIP 0
    ARGS --filter=async/batch/* --kind=test --repeat=2)

gentest_add_cmake_script_test(
    NAME async_batch_non_tty_plain
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/batch/* --kind=test
    DEFINES
        "EXPECT_RC=0"
        "FORBID_SUBSTRINGS=RUNNING|SUSPENDED|YIELDED")

gentest_add_check_counts(
    NAME async_live_demo_cooperative
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/live_demo/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_fail_fast_stops_after_async_failure
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast/00_async_fail"
        "FORBID_SUBSTRING=async/fail_fast/01_sync_should_not_run")

gentest_add_cmake_script_test(
    NAME async_fail_fast_stops_ready_snapshot
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_snapshot/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_snapshot/00_async_fail_after_release"
        "FORBID_SUBSTRING=fail-fast allowed a later ready async case to run")

gentest_add_cmake_script_test(
    NAME async_fail_fast_self_adopted_no_hang
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    ARGS --filter=async/fail_fast_self_adopted/* --kind=test --fail-fast --no-color
    DEFINES
        "TIMEOUT_SEC=5"
        "EXPECT_RC=1")

gentest_add_cmake_script_test(
    NAME async_fail_fast_self_adopted_stops_later_case
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_self_adopted/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_self_adopted/00_async_fails_with_adopted_worker"
        "FORBID_SUBSTRING=fail-fast allowed a later self-adopted sync case to run")

gentest_add_cmake_script_test(
    NAME async_fail_fast_done_adopted_late_logs_worker
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_done_adopted_late/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=adopted worker logged after completed async cancellation|[ FAIL ] async/fail_fast_done_adopted_late/01_sync_failure"
        "FORBID_SUBSTRING=fail-fast allowed a later sync case after late adopted worker log")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_adopted_context_no_abort
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_adopted_context/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_cancel_adopted_context/01_sync_failure"
        "FORBID_SUBSTRINGS=fail-fast cancellation resumed pending adopted context case|without an active test context")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_released_context_aborts
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_released_context/* --kind=test --fail-fast --include-death --no-color
    DEFINES
        "EXPECT_RC=NONZERO"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fail_fast_cancel_released_context/01_sync_failure|without an active test context")

set_property(TEST async_fail_fast_cancel_released_context_aborts APPEND PROPERTY LABELS "death")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_local_fixture_runs_teardown
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_local_fixture/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_cancel_local_fixture/01_sync_failure"
        "FORBID_SUBSTRINGS=fail-fast cancellation resumed pending local fixture case|fail-fast canceled async local fixture without teardown")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_adopted_local_fixture_runs_teardown
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_adopted_local_fixture/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_cancel_adopted_local_fixture/01_sync_failure"
        "FORBID_SUBSTRINGS=fail-fast canceled adopted async local fixture without teardown|fail-fast canceled adopted async local fixture destroyed without teardown|fail-fast canceled adopted async frame was not destroyed after adopted release|fail-fast cancellation resumed adopted local fixture case")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_releases_body_before_teardown
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_order/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fail_fast_cancel_order/01_sync_failure|canceled body local released first"
        "FORBID_SUBSTRING=canceled body local outlived its fixture")

gentest_add_cmake_script_test(
    NAME async_unresumable_releases_body_before_teardown
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/unresumable_order/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fixture/unresumable_order/00_never|cannot resume async test|canceled body local released first"
        "FORBID_SUBSTRING=canceled body local outlived its fixture")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_admits_late_worker
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_late_worker/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fail_fast_cancel_late_worker/01_sync_failure|late worker logged during fail-fast cancellation"
        "FORBID_SUBSTRING=without an active test context")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_stops_unguarded_worker_in_teardown
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_unguarded_worker/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fail_fast_cancel_unguarded_worker/01_sync_failure|unguarded worker was stopped by its fixture"
        "FORBID_SUBSTRING=without an active test context")

gentest_add_cmake_script_test(
    NAME async_unresumable_stops_unguarded_worker_in_teardown
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/fixture/unresumable_unguarded_worker --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fixture/unresumable_unguarded_worker|cannot resume async test|unguarded worker was stopped by its fixture"
        "FORBID_SUBSTRING=without an active test context")

gentest_add_cmake_script_test(
    NAME async_foreign_coroutine_rethrow_releases_locals
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/foreign_coroutine/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=Summary: passed 1/2; failed 1|[ FAIL ] async/foreign_coroutine/00_rethrows|unexpected std::exception: failure in a foreign coroutine")

gentest_add_cmake_script_test(
    NAME async_unresumable_destruction_resumes_waiting_cases
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/blocked/released_by_destruction/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=Summary: passed 1/4; failed 2; skipped 0; blocked 1|[ BLOCKED ] async/blocked/released_by_destruction/01_promise_waiter|event waiter resumed after the owner was destroyed|async event key 'still never set' was not set")

gentest_add_cmake_script_test(
    NAME async_unresumable_join_reports_held_exceptions
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/blocked/joined/0*_when_* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS='nothing finishes the join' was not set; another operation already threw std::exception: outer root cause; another operation already threw std::exception: inner root cause|cannot resume async test|another operation already failed: winning failure")

gentest_add_cmake_script_test(
    NAME async_unresumable_wait_omits_caught_join_exception
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/blocked/joined/02_already_caught --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=the join rethrew|async event key 'nothing sets this event' was not set"
        "FORBID_SUBSTRINGS=another operation|caught root cause")

gentest_add_cmake_script_test(
    NAME async_unresumable_setup_reports_held_exception
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/fixture/joined_setup --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING='nothing finishes setUp' was not set; another operation already threw std::exception: joined setup root cause")

gentest_add_cmake_script_test(
    NAME async_shared_setup_reports_every_failure
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/checked_setup/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=blocked 4|check before the assertion|assertion after the check|check before the exception|std::exception: exception after the check|check before the wait|'wait after the check' was not set|check before the skip"
        "FORBID_SUBSTRINGS=skip after the check|a case ran without its shared fixture"
        # The run lists each of the four failed checks twice. Two blocked cases name their check.
        "EXPECT_COUNT_SUBSTRING=check before the"
        "EXPECT_COUNT=10")

gentest_add_cmake_script_test(
    NAME async_unresumable_admits_late_worker
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/blocked/never_with_late_worker --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/blocked/never_with_late_worker|cannot resume async test|late worker logged after its case could not resume"
        "FORBID_SUBSTRING=without an active test context")

gentest_add_cmake_script_test(
    NAME async_unresumable_admits_sequential_workers
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/blocked/never_with_sequential_workers --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/blocked/never_with_sequential_workers|first job after the cancellation|second job after the cancellation"
        "FORBID_SUBSTRING=without an active test context")

gentest_add_cmake_script_test(
    NAME async_unresumable_setup_admits_late_worker
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/fixture/late_worker_setup --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ BLOCKED ] async/fixture/late_worker_setup|late worker logged after setUp could not resume"
        "FORBID_SUBSTRING=without an active test context")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_slow_adopted_waits_for_release
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_slow_adopted/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_cancel_slow_adopted/01_sync_failure"
        "FORBID_SUBSTRINGS=fail-fast cancellation resumed slow adopted case|fail-fast slow adopted worker did not finish|fail-fast slow canceled adopted async frame was not destroyed after adopted release")

gentest_add_cmake_script_test(
    NAME async_fail_fast_cancel_adopted_skip_no_abort
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_cancel_adopted_skip/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_cancel_adopted_skip/01_sync_failure"
        "FORBID_SUBSTRINGS=fail-fast cancellation resumed adopted skip case|without an active test context")

gentest_add_cmake_script_test(
    NAME async_local_unresumable_teardown_reports_failure
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/local_unresumable_teardown/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fixture/local_unresumable_teardown/00_async_never|cannot resume async test; suspended at tests/async/cases.cpp|local async fixture teardown should report after unresumable body|async-local-unresumable-teardown-marker|async-default-argument-released")

gentest_add_cmake_script_test(
    NAME async_fail_fast_final_drain_stops_ready_snapshot
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fail_fast_final_drain/* --kind=test --fail-fast --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=[ FAIL ] async/fail_fast_final_drain/00_async_fail_after_adopted_release"
        "FORBID_SUBSTRING=fail-fast final drain allowed a later ready async case to run")

# #263: a yield()-polling case must let later cases in its group start under --fail-fast.
gentest_add_cmake_script_test(
    NAME async_fail_fast_yield_poll_lets_later_case_start
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoTimeout.cmake"
    ARGS --filter=async/fail_fast_yield_poll/* --kind=test --fail-fast --no-color
    DEFINES
        "TIMEOUT_SEC=10"
        "EXPECT_RC=0")

gentest_add_check_counts(
    NAME async_yield_poll_lets_later_case_start
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/fail_fast_yield_poll/* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_timer_sleep_fairness
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 4
    FAIL 0
    SKIP 0
    ARGS --filter=async/timer/* --kind=test --no-color)

# A runner that waits for the pending maximum deadline must fail as a deadlock.
set_tests_properties(async_timer_sleep_fairness PROPERTIES TIMEOUT 10)

gentest_add_check_counts(
    NAME async_timer_stress_repeat
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 160
    FAIL 0
    SKIP 0
    ARGS --filter=async/timer_stress/* --kind=test --repeat=20 --no-color)

gentest_add_check_counts(
    NAME async_wait_for_event
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/wait_for/event* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_wait_for_future
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 3
    FAIL 0
    SKIP 0
    ARGS --filter=async/wait_for/future* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_wait_for_awaitable
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 5
    FAIL 0
    SKIP 0
    ARGS --filter=async/wait_for/awaitable* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_lvalue_concurrent_await
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --filter=async/lvalue_await/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_lvalue_concurrent_await_diagnostic
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/lvalue_await/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/lvalue_await/01_concurrent_waiter|gentest::awaitable already has an active waiter (concurrent co_await is not supported)")

gentest_add_cmake_script_test(
    NAME async_wait_for_no_raw_this_token_callbacks
    PROG ${CMAKE_COMMAND}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS -E cat "${PROJECT_SOURCE_DIR}/include/gentest/async.h"
    DEFINES
        "EXPECT_RC=0"
    ENCODED_DEFINES
        "FORBID_SUBSTRING=7365745f6265666f72655f706f7374285b74686973")

gentest_add_check_counts(
    NAME async_live_slow_demo_inventory
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    LIST
    CASES 8
    ARGS --kind=test)

gentest_add_check_counts(
    NAME async_live_slow_pingpong_demo
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async_live_slow/pingpong/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_live_slow_pingpong_terminal_tail_zero
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncPingPongTerminal.cmake"
    ARGS --filter=async_live_slow/pingpong/* --kind=test --async-log-tail=0 --no-color)

gentest_add_cmake_script_test(
    NAME async_live_canceled_teardown_log
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncLiveTerminal.cmake"
    ARGS --run=async/fixture/local_unresumable_teardown/00_async_never --log-output=all --no-color
    DEFINES "EXPECT_TEARDOWN_LOG=unresumable teardown log")

gentest_add_cmake_script_test(
    NAME async_live_keeps_sync_output
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncLiveTerminal.cmake"
    ARGS --filter=async/live_direct/* --kind=test --no-color
    DEFINES "EXPECT_SYNC_OUTPUT=1")

gentest_add_cmake_script_test(
    NAME async_live_slow_terminal_rendering
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncLiveTerminal.cmake"
    ARGS --filter=async_live_slow/panel/* --kind=test
    DEFINES
        "EXPECT_LOG_TAIL=1")

gentest_add_cmake_script_test(
    NAME async_live_slow_terminal_rendering_no_color
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncLiveTerminal.cmake"
    ARGS --filter=async_live_slow/panel/* --kind=test --no-color
    DEFINES
        "EXPECT_LOG_TAIL=1")

gentest_add_cmake_script_test(
    NAME async_live_slow_terminal_rendering_log_tail_zero
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncLiveTerminal.cmake"
    ARGS --filter=async_live_slow/panel/* --kind=test --async-log-tail=0
    DEFINES
        "FORBID_LOG_TAIL=1")

gentest_add_cmake_script_test(
    NAME async_live_slow_captured_terminal_plain_codex
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncPlainCapturedTerminal.cmake"
    ARGS --run=async_live_slow/panel/02_short_pass --kind=test
    DEFINES
        "CAPTURE_ENV=CODEX_CI")

gentest_add_cmake_script_test(
    NAME async_live_slow_captured_terminal_plain_ci
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncPlainCapturedTerminal.cmake"
    ARGS --run=async_live_slow/panel/02_short_pass --kind=test
    DEFINES
        "CAPTURE_ENV=CI")

gentest_add_cmake_script_test(
    NAME async_live_slow_captured_terminal_plain_dumb
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_live_slow_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckAsyncPlainCapturedTerminal.cmake"
    ARGS --run=async_live_slow/panel/02_short_pass --kind=test
    DEFINES
        "CAPTURE_ENV=TERM_DUMB")

# These cases are interactive demos with deliberate pacing, rather than timer
# precision tests. Keep their handoffs, logs, and real terminal redraw checks.
set_property(TEST
    async_live_slow_pingpong_demo
    async_live_slow_pingpong_terminal_tail_zero
    async_live_slow_terminal_rendering
    async_live_slow_terminal_rendering_no_color
    async_live_slow_terminal_rendering_log_tail_zero
    async_live_slow_captured_terminal_plain_codex
    async_live_slow_captured_terminal_plain_ci
    async_live_slow_captured_terminal_plain_dumb
    APPEND PROPERTY ENVIRONMENT "GENTEST_ASYNC_DEMO_FAST=1")

gentest_add_check_counts(
    NAME async_value_discard
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=async/value/discard)

gentest_add_check_counts(
    NAME async_local_fixture
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=async/fixture/local_async)

gentest_add_check_counts(
    NAME async_mixed_fixtures
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=async/fixture/mixed)

gentest_add_check_counts(
    NAME async_parameterized_temporary
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --filter=async/parameterized/temporary* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_parameterized_values
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 3
    FAIL 0
    SKIP 0
    ARGS --filter=async/parameterized/value* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_template_types
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/template/type* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_template_dependent_return
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/template/dependent_return<int> --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/template/dependent_return<int>|resumed typed coroutine")

gentest_add_check_counts(
    NAME async_inventory
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    LIST
    CASES 133
    ARGS --kind=test)

gentest_add_cmake_script_test(
    NAME async_case_sync_fn_reports_error
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/case_api/sync_fn_async_guard --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/case_api/sync_fn_async_guard|async test invoked through synchronous Case::fn")

gentest_add_cmake_script_test(
    NAME async_inventory_fixture_cases
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --list --kind=test
    DEFINES
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRINGS=async/fixture/local_lifecycle/00_async_use|async/fixture/local_teardown_dual_failure|async/fixture/shared_suite/00_async_wait|async/fixture/shared_global/01_async_wait|async/fixture/shared_suite_unresumable/00_async_never|async/fixture/shared_global_unresumable/00_async_never|async/fixture/group_fence/00_async_wait|async/fixture/group_fence/02_suite_check|async/fixture/group_fence_suite/00_async_wait")

gentest_add_check_counts(
    NAME async_local_fixture_lifecycle
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --filter=async/fixture/local_lifecycle/* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_shared_fixture_adopted_setup
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    ARGS --run=async/fixture/shared_async_adopted_setup --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_local_teardown_preserves_primary_failure
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/fixture/local_teardown_dual_failure --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=async-body-primary-marker"
        "FORBID_SUBSTRING=async-teardown-secondary-marker")

gentest_add_check_counts(
    NAME async_shared_suite_fixture_mixed
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 3
    FAIL 0
    SKIP 0
    ARGS --filter=async/fixture/shared_suite/* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_shared_suite_fixture_repeat
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 6
    FAIL 0
    SKIP 0
    ARGS --filter=async/fixture/shared_suite/* --kind=test --repeat=2 --no-color)

gentest_add_check_counts(
    NAME async_shared_global_fixture_mixed
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 4
    FAIL 0
    SKIP 0
    ARGS --filter=async/fixture/shared_global/* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_shared_global_fixture_repeat
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 8
    FAIL 0
    SKIP 0
    ARGS --filter=async/fixture/shared_global/* --kind=test --repeat=2 --no-color)

gentest_add_check_counts(
    NAME async_shared_suite_fixture_unresumable
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --filter=async/fixture/shared_suite_unresumable/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_shared_suite_fixture_unresumable_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/shared_suite_unresumable/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=cannot resume async test; suspended at tests/async/cases.cpp:|suite fixture resume handle was not signalled"
        "FORBID_SUBSTRINGS=[ BLOCKED ] async/fixture/shared_suite_unresumable/00_async_never|fixture teardown failed|gentest/shared_fixture_teardown")

gentest_add_check_counts(
    NAME async_shared_global_fixture_unresumable
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --filter=async/fixture/shared_global_unresumable/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_shared_global_fixture_unresumable_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/shared_global_unresumable/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=cannot resume async test; suspended at tests/async/cases.cpp:|global fixture resume handle was not signalled"
        "FORBID_SUBSTRINGS=[ BLOCKED ] async/fixture/shared_global_unresumable/00_async_never|fixture teardown failed|gentest/shared_fixture_teardown")

gentest_add_check_counts(
    NAME async_fixture_group_fence
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --filter=async/fixture/group_fence/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_fixture_group_fence_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/group_fence/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=cannot resume async test; suspended at tests/async/cases.cpp:|fixture group boundary was crossed"
        "FORBID_SUBSTRING=[ BLOCKED ] async/fixture/group_fence/00_async_wait")

gentest_add_check_counts(
    NAME async_fixture_suite_group_fence
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --filter=async/fixture/group_fence_suite/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_fixture_suite_group_fence_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/fixture/group_fence_suite/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=cannot resume async test; suspended at tests/async/cases.cpp:|suite fixture group boundary was crossed"
        "FORBID_SUBSTRING=[ BLOCKED ] async/fixture/group_fence_suite/00_async_wait")

gentest_add_check_counts(
    NAME async_adopted_resume
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/adopted_resume/* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_promise_first_terminal_wins
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 2
    FAIL 0
    SKIP 0
    ARGS --filter=async/promise/order/* --kind=test --no-color)

gentest_add_check_counts(
    NAME async_promise_pre_blocked_before_wait
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --run=async/promise/pre_blocked_before_wait --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_promise_pre_blocked_before_wait_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/promise/pre_blocked_before_wait --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ BLOCKED ] async/promise/pre_blocked_before_wait|pre-completed dependency cannot resume")

gentest_add_check_counts(
    NAME async_explicit_blocked
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --filter=async/blocked/explicit/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_explicit_blocked_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/blocked/explicit/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ BLOCKED ] async/blocked/explicit/00_waiter|external dependency cannot resume")

gentest_add_cmake_script_test(
    NAME async_blocked_after_failure_reports_failure
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/blocked/after_failure --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/blocked/after_failure|failure-before-blocked-marker"
        "FORBID_SUBSTRING=[ BLOCKED ] async/blocked/after_failure")

gentest_add_check_counts(
    NAME async_empty_reason_blocked
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 1
    FAIL 0
    SKIP 0
    BLOCKED 1
    EXPECT_RC 1
    ARGS --filter=async/blocked/empty_reason/* --kind=test --no-color)

gentest_add_cmake_script_test(
    NAME async_empty_reason_blocked_default_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --filter=async/blocked/empty_reason/* --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=[ BLOCKED ] async/blocked/empty_reason/00_waiter|async promise cannot resume")

gentest_add_check_counts(
    NAME async_outcome_xfail_expect_fail
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 0
    SKIP 0
    XFAIL 1
    XPASS 0
    ARGS --run=async/outcome/xfail_expect_fail_after_suspend --kind=test --no-color)

gentest_add_check_counts(
    NAME async_outcome_xfail_throw
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 0
    SKIP 0
    XFAIL 1
    XPASS 0
    ARGS --run=async/outcome/xfail_throw_after_suspend --kind=test --no-color)

gentest_add_check_counts(
    NAME async_outcome_xpass
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 0
    SKIP 0
    XFAIL 0
    XPASS 1
    EXPECT_RC 1
    ARGS --run=async/outcome/xfail_xpass_after_suspend --kind=test --no-color)

gentest_add_check_counts(
    NAME async_outcome_skip_overrides_xfail
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 0
    SKIP 1
    XFAIL 0
    XPASS 0
    ARGS --run=async/outcome/skip_overrides_xfail_after_suspend --kind=test --no-color)

gentest_add_check_counts(
    NAME async_outcome_runtime_skip_after_suspend
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 0
    SKIP 1
    XFAIL 0
    XPASS 0
    ARGS --run=async/outcome/runtime_skip_after_suspend --kind=test --no-color)

gentest_add_check_counts(
    NAME async_outcome_skip_after_failure_is_fail
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 1
    SKIP 0
    XFAIL 0
    XPASS 0
    EXPECT_RC 1
    ARGS --run=async/outcome/skip_after_failure_is_fail_after_suspend --kind=test --no-color)

gentest_add_check_counts(
    NAME async_waiter_lifetime_process_exit
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --run=async/waiter_lifetime/process_exit_unresumable --kind=test --no-color)

gentest_add_check_counts(
    NAME async_unresumable_failure
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --run=async/blocked/never)

gentest_add_cmake_script_test(
    NAME async_unresumable_failure_reason
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/blocked/never --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=cannot resume async test; suspended at tests/async/cases.cpp:"
        "FORBID_SUBSTRING=[ BLOCKED ] async/blocked/never")

gentest_add_cmake_script_test(
    NAME async_unresumable_failure_location
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/blocked/never --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=cannot resume async test; suspended at tests/async/cases.cpp:"
        "FORBID_SUBSTRINGS=[ BLOCKED ] async/blocked/never|last suspend backtrace|#0")

gentest_add_cmake_script_test(
    NAME async_yield_stale_suspend_state_cleared
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS --run=async/yield/unsupported_suspend_after_yield --kind=test --no-color
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRING=cannot resume async test"
        "FORBID_SUBSTRINGS=yielded cooperatively|suspended at tests/async/cases.cpp:")

gentest_add_check_counts(
    NAME async_selected_dependency_unresumable
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    PASS 0
    FAIL 1
    SKIP 0
    BLOCKED 0
    EXPECT_RC 1
    ARGS --run=async/batch/client)
