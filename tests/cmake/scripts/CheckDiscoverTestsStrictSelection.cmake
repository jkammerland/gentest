# Build each strict-selection policy once, independently of the repeated
# configuration checks for the Windows Debug death-harness gate.
set(_gentest_discover_fixture_name discover_tests_strict_selection)
include("${CMAKE_CURRENT_LIST_DIR}/CheckDiscoverTestsCommon.cmake")

# Both entry paths must reject genuinely empty inventories, not merely an empty
# TEST_LIST: unmatched-bracket names still produce real CTest registrations.
foreach(_mode IN ITEMS POST_BUILD PRE_TEST)
  foreach(_policy IN ITEMS missing empty bracket skipped false_like skipped_death missing_supervisor)
    set(_policy_dir "${_work_dir}/strict-${_mode}-${_policy}")
    set(_filter "demo/not-present")
    set(_empty OFF)
    set(_large OFF)
    set(_expect_failure TRUE)
    set(_expected_error "FAIL_ON_EMPTY is enabled")
    if(_policy STREQUAL "empty")
      set(_empty ON)
      set(_filter "*")
    elseif(_policy STREQUAL "bracket")
      set(_filter "demo/lone[")
      set(_expect_failure FALSE)
    elseif(_policy STREQUAL "skipped")
      set(_filter "demo/skip")
      set(_expect_failure FALSE)
    elseif(_policy STREQUAL "false_like")
      set(_filter "OFF")
    elseif(_policy STREQUAL "skipped_death")
      set(_filter "demo/death_skip")
    elseif(_policy STREQUAL "missing_supervisor")
      # Cross the output chunk boundary before the last case requires a supervisor.
      set(_filter "*")
      set(_large ON)
      set(_expected_error "GENTEST_SUPERVISE_EXECUTABLE")
    endif()
    # Use direct argv here: the unmatched bracket is not a CMake-list value.
    execute_process(
      COMMAND "${CMAKE_COMMAND}" ${_cmake_gen_args} -S "${SOURCE_DIR}" -B "${_policy_dir}"
        ${_cmake_cache_args} "-DGENTEST_DISCOVER_POLICY_FILTER=${_filter}"
        "-DGENTEST_SUPERVISE_EXECUTABLE=${_work_dir}/missing-supervisor"
        "-DGENTEST_DISCOVER_POLICY_MODE=${_mode}" "-DGENTEST_DISCOVER_POLICY_EMPTY=${_empty}" "-DGENTEST_DISCOVER_POLICY_LARGE=${_large}"
      RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(NOT _rc EQUAL 0)
      message(FATAL_ERROR "Strict discovery configure failed: ${_out}\n${_err}")
    endif()
    set(_policy_build --build "${_policy_dir}")
    if(BUILD_CONFIG)
      list(APPEND _policy_build --config "${BUILD_CONFIG}")
    endif()
    execute_process(COMMAND "${CMAKE_COMMAND}" ${_policy_build}
      RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    if(_mode STREQUAL "PRE_TEST")
      if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Strict discovery fixture build failed: ${_out}\n${_err}")
      endif()
      execute_process(COMMAND "${_ctest_cmd}" --test-dir "${_policy_dir}" --show-only=json-v1 ${_ctest_common_args}
        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    endif()
    if(_large AND _mode STREQUAL "PRE_TEST")
      if(_rc EQUAL 0 OR NOT "${_out}\n${_err}" MATCHES "${_expected_error}")
        message(FATAL_ERROR "First large discovery should reject missing supervisor: ${_out}\n${_err}")
      endif()
      # The same failing inventory must be discovered again, never cached in part.
      execute_process(COMMAND "${_ctest_cmd}" --test-dir "${_policy_dir}" --show-only=json-v1 ${_ctest_common_args}
        RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    endif()
    if(_expect_failure)
      if(_rc EQUAL 0 OR NOT "${_out}\n${_err}" MATCHES "${_expected_error}")
        message(FATAL_ERROR "Expected strict ${_mode}/${_policy} discovery rejection: ${_rc}\n${_out}\n${_err}")
      endif()
      if(_large AND _mode STREQUAL "PRE_TEST")
        execute_process(COMMAND "${CMAKE_COMMAND}" -E env GENTEST_FIXTURE_MALFORMED=1 --
          "${_ctest_cmd}" --test-dir "${_policy_dir}" --show-only=json-v1 ${_ctest_common_args}
          RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
        file(GLOB _pending "${_policy_dir}/*.tmp")
        if(_rc EQUAL 0 OR NOT "${_out}\n${_err}" MATCHES "is_death" OR _pending)
          message(FATAL_ERROR "Malformed final entry must fail without leaving files: ${_pending}\n${_err}")
        endif()

        execute_process(COMMAND "${CMAKE_COMMAND}" -E env GENTEST_FIXTURE_DOUBLE_ENCODED=1 --
          "${_ctest_cmd}" --test-dir "${_policy_dir}" --show-only=json-v1 ${_ctest_common_args}
          RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
        if(_rc EQUAL 0 OR NOT "${_out}\n${_err}" MATCHES "Invalid gentest inventory")
          message(FATAL_ERROR "Discovery should reject double-encoded objects: ${_err}")
        endif()

        # Only inventory is requested, so a stand-in executable suffices.
        file(COPY_FILE "${CMAKE_COMMAND}" "${_work_dir}/missing-supervisor")
        execute_process(COMMAND "${_ctest_cmd}" --test-dir "${_policy_dir}" --show-only=json-v1 ${_ctest_common_args}
          RESULT_VARIABLE _rc OUTPUT_VARIABLE _inventory ERROR_VARIABLE _err)
        if(NOT _rc EQUAL 0)
          message(FATAL_ERROR "Discovery did not recover after the supervisor became available: ${_err}")
        endif()
        string(JSON _count LENGTH "${_inventory}" tests)
        string(JSON _last GET "${_inventory}" tests 300 name)
        if(NOT _count EQUAL 301 OR NOT _last STREQUAL "death/demo/death")
          message(FATAL_ERROR "Recovered ${_count} registrations ending with '${_last}', expected all 301")
        endif()
      endif()
    else()
      if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Strict ${_mode}/${_policy} must register its match: ${_rc}\n${_out}\n${_err}")
      endif()
      execute_process(COMMAND "${_ctest_cmd}" --test-dir "${_policy_dir}" --show-only=json-v1 ${_ctest_common_args}
        RESULT_VARIABLE _rc OUTPUT_VARIABLE _inventory ERROR_VARIABLE _err)
      if(NOT _rc EQUAL 0)
        message(FATAL_ERROR "Strict discovery inventory failed: ${_err}")
      endif()
      string(JSON _count LENGTH "${_inventory}" tests)
      if(NOT _count EQUAL 1)
        message(FATAL_ERROR "Expected exactly one strict discovery match: ${_inventory}")
      endif()
    endif()
  endforeach()
endforeach()

message(STATUS "gentest_discover_tests strict selection passed")
