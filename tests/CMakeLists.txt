include(GentestTests)

# The Allure writer is always built; its tests run unless turned off here. Declared
# first because Regressions.cmake adds Allure checks too.
option(GENTEST_ENABLE_ALLURE_TESTS "Enable Allure writer tests" ON)

add_executable(gentest_selection_tests selection/cases.cpp selection/cases.hpp)
target_link_libraries(gentest_selection_tests PRIVATE gentest::gentest_main)
target_compile_features(gentest_selection_tests PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_selection_tests)
gentest_add_python_program_test(NAME selected_cases_contract
    PROG gentest_selection_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_selected_cases.py)
set_tests_properties(selected_cases_contract PROPERTIES LABELS "public-api;runner")

_gentest_resolve_supervisor(_gentest_host_supervisor)
add_executable(gentest_discover_exact_probe cmake/discover_exact/main.cpp)
if(TARGET gentest_supervise AND NOT CMAKE_CROSSCOMPILING AND NOT GENTEST_SUPERVISE_EXECUTABLE)
    add_dependencies(gentest_discover_exact_probe gentest_supervise)
endif()
target_link_libraries(gentest_discover_exact_probe PRIVATE gentest::gentest)
target_compile_features(gentest_discover_exact_probe PRIVATE cxx_std_20)
gentest_add_python_program_test(NAME discover_exact_contract
    PROG gentest_discover_exact_probe
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_discover_exact.py
    ARGS ${CMAKE_COMMAND} ${CMAKE_CTEST_COMMAND} "${CMAKE_GENERATOR}" "${_gentest_host_supervisor}")
set_tests_properties(discover_exact_contract PROPERTIES LABELS "public-api;runner;cmake")

# Shared fixtures activate only when selected runnable cases acquire them.
add_executable(gentest_fixture_selection_tests fixture_selection/main.cpp fixture_selection/cases.cpp fixture_selection/cases.hpp)
target_link_libraries(gentest_fixture_selection_tests PRIVATE gentest::gentest)
target_compile_features(gentest_fixture_selection_tests PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_fixture_selection_tests)
gentest_add_python_program_test(NAME fixture_selection_contract
    PROG gentest_fixture_selection_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_fixture_selection.py)
set_tests_properties(fixture_selection_contract PROPERTIES LABELS "public-api;runner;fixtures")

# Exercise actual value preservation under optimization even in Debug builds.
add_executable(gentest_bench_util_value_tests bench_util/values.cpp bench_util/values.hpp)
target_link_libraries(gentest_bench_util_value_tests PRIVATE gentest::gentest_main)
target_compile_features(gentest_bench_util_value_tests PRIVATE cxx_std_20)
if(MSVC)
    # Native MSVC Debug enables /RTC1, which is incompatible with /O2.
    target_compile_options(gentest_bench_util_value_tests PRIVATE "$<$<NOT:$<CONFIG:Debug>>:/O2>")
else()
    target_compile_options(gentest_bench_util_value_tests PRIVATE -O2)
endif()
gentest_attach_codegen(gentest_bench_util_value_tests)
add_test(NAME bench_util_values COMMAND gentest_bench_util_value_tests --kind=test --no-color)
set_tests_properties(bench_util_values PROPERTIES LABELS "benchmarks;public-api")

add_executable(gentest_report_stream_tests report_stream/main.cpp report_stream/cases.cpp report_stream/cases.hpp)
target_link_libraries(gentest_report_stream_tests PRIVATE gentest::gentest)
target_compile_features(gentest_report_stream_tests PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_report_stream_tests)
gentest_add_python_program_test(NAME report_stream_contract
    PROG gentest_report_stream_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_report_stream.py)
set_tests_properties(report_stream_contract PROPERTIES LABELS "public-api;runner;reporting")

# Optimized code is the observable behavior of an anti-optimization helper.
set(_gentest_bench_util_probes bench_util_optimization)
if(CMAKE_CXX_COMPILER_ID MATCHES "^(GNU|Clang|AppleClang)$")
    list(APPEND _gentest_bench_util_probes bench_util_optimization_coverage)
endif()
foreach(_gentest_probe IN LISTS _gentest_bench_util_probes)
    set(_gentest_probe_flags "${CMAKE_CXX_FLAGS}")
    if(_gentest_probe STREQUAL "bench_util_optimization_coverage")
        string(APPEND _gentest_probe_flags " --coverage")
    endif()
    gentest_add_cmake_script_test(
        NAME ${_gentest_probe}
        NO_EMULATOR
        PROG ${CMAKE_COMMAND}
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBenchUtilOptimization.cmake"
        DEFINES
            "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/${_gentest_probe}"
            "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "CXX_COMPILER=${CMAKE_CXX_COMPILER}"
            "CXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
            "CXX_COMPILER_ARG1=${CMAKE_CXX_COMPILER_ARG1}"
            "CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}"
            "CXX_SYSROOT=${CMAKE_SYSROOT}"
            "CXX_FLAGS=${_gentest_probe_flags}"
            "PYTHON=${Python3_EXECUTABLE}")
    set_tests_properties(${_gentest_probe} PROPERTIES LABELS "benchmarks;public-api")
endforeach()
unset(_gentest_bench_util_probes)
unset(_gentest_probe)
unset(_gentest_probe_flags)

add_executable(gentest_benchmark_measurement_tests benchmark_measurements/main.cpp benchmark_measurements/cases.cpp
    benchmark_measurements/cases.hpp benchmark_measurements/allocation.cpp)
target_link_libraries(gentest_benchmark_measurement_tests PRIVATE gentest::gentest)
target_compile_features(gentest_benchmark_measurement_tests PRIVATE cxx_std_20)

# TSan owns the global new/delete definitions. Wrap calls to scalar new on ELF
# instead, so deterministic allocation failures still exercise the same tests.
gentest_detect_thread_sanitizer(_gentest_measurement_tsan)
if(_gentest_measurement_tsan AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    if(CMAKE_SIZEOF_VOID_P EQUAL 8)
        set(_gentest_measurement_new_symbol _Znwm)
    else()
        set(_gentest_measurement_new_symbol _Znwj)
    endif()
    target_compile_definitions(gentest_benchmark_measurement_tests PRIVATE
        "GENTEST_TEST_REAL_NEW=__real_${_gentest_measurement_new_symbol}"
        "GENTEST_TEST_WRAP_NEW=__wrap_${_gentest_measurement_new_symbol}")
    target_link_options(gentest_benchmark_measurement_tests PRIVATE "LINKER:--wrap=${_gentest_measurement_new_symbol}")
    unset(_gentest_measurement_new_symbol)
endif()
unset(_gentest_measurement_tsan)

gentest_attach_codegen(gentest_benchmark_measurement_tests)
gentest_add_python_program_test(NAME benchmark_measurement_contract
    PROG gentest_benchmark_measurement_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_benchmark_measurements.py)
set_tests_properties(benchmark_measurement_contract PROPERTIES LABELS "public-api;runner;reporting")
include("${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleFixtureCommon.cmake")

option(GENTEST_REQUIRE_THIRD_PARTY_MOCK_CONSUMERS "Require real GMock/doctest generated-mock consumers in CMake regressions" OFF)
option(GENTEST_REQUIRE_TROMPELOEIL_MOCK_CONSUMER "Require real Trompeloeil generated-mock consumer in CMake regressions" OFF)
option(GENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS "Skip Windows Debug death tests that hang on CI" OFF)

if(NOT TARGET gentest_test_suites)
    add_custom_target(gentest_test_suites)
endif()
add_dependencies(gentest_test_suites gentest_benchmark_measurement_tests)
add_dependencies(gentest_test_suites gentest_bench_util_value_tests)
add_dependencies(gentest_test_suites gentest_report_stream_tests)
add_dependencies(gentest_test_suites gentest_selection_tests gentest_discover_exact_probe)
add_dependencies(gentest_test_suites gentest_fixture_selection_tests)

if(_gentest_host_supervisor AND (NOT CMAKE_CROSSCOMPILING OR CMAKE_CROSSCOMPILING_EMULATOR))
    # Use a real runner for the watchdog and a separate host process for each verdict.
    add_executable(gentest_supervisor_probe death_supervisor/probe.cpp)
    target_link_libraries(gentest_supervisor_probe PRIVATE gentest_runtime)
    add_dependencies(gentest_test_suites gentest_supervisor_probe)
    gentest_discover_tests(gentest_supervisor_probe TEST_PREFIX "supervised/" TEST_FILTER "probe/death"
        DEATH_EXPECT_SUBSTRING "fatal diagnostic" DEATH_TIMEOUT_MS 30000 DEATH_INACTIVITY_MS 10000)
    get_property(_gentest_probe_emulator TARGET gentest_supervisor_probe PROPERTY CROSSCOMPILING_EMULATOR)
    add_test(NAME death_supervisor
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_death_supervisor.py
            "${_gentest_host_supervisor}" "$<TARGET_FILE:gentest_supervisor_probe>"
            "$<TARGET_FILE:gentest_regression_local_fixture_teardown_noexceptions>" ${_gentest_probe_emulator})
    set_tests_properties(death_supervisor PROPERTIES LABELS "runner;death")
endif()

if(TARGET gentest_supervise)
    add_executable(gentest_process_checks process_owner/main.cpp)
    target_link_libraries(gentest_process_checks PRIVATE gentest::process)
    target_compile_definitions(gentest_process_checks PRIVATE PROCESS_PYTHON="${Python3_EXECUTABLE}")
    add_dependencies(gentest_test_suites gentest_process_checks)
    add_test(NAME process_owner COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/process_owner/run.py"
        "$<TARGET_FILE:gentest_process_checks>")
    set_tests_properties(process_owner PROPERTIES LABELS "runner" TIMEOUT 60)

    add_executable(gentest_process_cleanup_checks process_owner/cleanup.cpp)
    target_link_libraries(gentest_process_cleanup_checks PRIVATE gentest::process)
    target_compile_definitions(gentest_process_cleanup_checks PRIVATE PROCESS_PYTHON="${Python3_EXECUTABLE}")
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        target_compile_definitions(gentest_process_cleanup_checks PRIVATE
            GENTEST_WRAP_KILL=__wrap_kill GENTEST_REAL_KILL=__real_kill
            GENTEST_WRAP_WAITPID=__wrap_waitpid GENTEST_REAL_WAITPID=__real_waitpid)
        target_link_options(gentest_process_cleanup_checks PRIVATE "LINKER:--wrap=kill" "LINKER:--wrap=waitpid")
    endif()
    add_dependencies(gentest_test_suites gentest_process_cleanup_checks)
    add_test(NAME process_cleanup_failures COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/process_owner/run.py"
        "$<TARGET_FILE:gentest_process_cleanup_checks>")
    set_tests_properties(process_cleanup_failures PROPERTIES LABELS "runner" TIMEOUT 60)

    gentest_add_python_program_test(NAME process_supervisor NO_EMULATOR
        PROG gentest_supervise
        SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_process_supervisor.py)
    set_tests_properties(process_supervisor PROPERTIES LABELS "runner" TIMEOUT 60)
endif()

add_executable(gentest_recording_tests recording/main.cpp recording/cases.hpp)
target_link_libraries(gentest_recording_tests PRIVATE gentest::gentest)
target_compile_features(gentest_recording_tests PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_recording_tests)
add_dependencies(gentest_test_suites gentest_recording_tests)
gentest_add_python_program_test(NAME runtime_recording
    PROG gentest_recording_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_runtime_recording.py
    ARGS ${CMAKE_CURRENT_BINARY_DIR}/recording-reports
    ${GENTEST_ENABLE_ALLURE_TESTS}
    "$<AND:$<BOOL:${GENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS}>,$<PLATFORM_ID:Windows>,$<CONFIG:Debug>>")
set_tests_properties(runtime_recording PROPERTIES LABELS "public-api;runner;reporting")

add_executable(gentest_recording_lifetime_tests recording_lifetime.cpp)
target_compile_features(gentest_recording_lifetime_tests PRIVATE cxx_std_20)
target_include_directories(gentest_recording_lifetime_tests PRIVATE ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(gentest_recording_lifetime_tests PRIVATE gentest::gentest)
add_dependencies(gentest_test_suites gentest_recording_lifetime_tests)
add_test(NAME runtime_recording_lifetime COMMAND gentest_recording_lifetime_tests)
set_tests_properties(runtime_recording_lifetime PROPERTIES LABELS "runner;reporting")

gentest_add_manual_regression(
    TARGET gentest_recording_shared_payloads_tests
    SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/recording_shared_payloads.cpp)
add_dependencies(gentest_test_suites gentest_recording_shared_payloads_tests)
add_test(NAME runtime_recording_shared_payloads COMMAND gentest_recording_shared_payloads_tests)
set_tests_properties(runtime_recording_shared_payloads PROPERTIES LABELS "runner;reporting")

add_test(NAME runtime_recording_example_verifier
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_check_example_reports.py)
set_tests_properties(runtime_recording_example_verifier PROPERTIES LABELS "reporting;scripts")

option(GENTEST_ENABLE_RECORDING_ADAPTER_TESTS "Test optional Glaze and cbor_tags recording adapters" OFF)
if(GENTEST_ENABLE_RECORDING_ADAPTER_TESTS)
    add_subdirectory(recording_adapters)
endif()

add_subdirectory(tool_core)

# Compile actual generated registrations and inspect their benchmark metadata.
add_executable(gentest_benchmark_codegen_tests benchmark_codegen/main.cpp benchmark_codegen/cases.hpp)
target_compile_features(gentest_benchmark_codegen_tests PRIVATE cxx_std_20)
target_link_libraries(gentest_benchmark_codegen_tests PRIVATE gentest::gentest)
gentest_attach_codegen(gentest_benchmark_codegen_tests)
add_dependencies(gentest_test_suites gentest_benchmark_codegen_tests)
add_test(NAME benchmark_codegen_metadata COMMAND gentest_benchmark_codegen_tests)
set_tests_properties(benchmark_codegen_metadata PROPERTIES LABELS "codegen;benchmarks;public-api")

add_executable(gentest_format_value_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/format_value.cpp)
target_compile_features(gentest_format_value_tests PRIVATE cxx_std_20)
target_link_libraries(gentest_format_value_tests PRIVATE gentest::gentest)
add_dependencies(gentest_test_suites gentest_format_value_tests)
add_test(NAME format_value COMMAND gentest_format_value_tests)
set_property(TEST format_value APPEND PROPERTY LABELS "public-api")

# Public assertion/formatting header regressions. Each program owns its case
# table: the failing cases pin their source lines with #line, and the death
# checks require the reported location to be the test's own file and line.
set(_gentest_assertion_header_tests throw_forms fmt_location minmax_macros)
# The Microsoft standard library defines std::any (used by gentest/async.h) only
# with RTTI enabled, so the RTTI-free build is covered on other libraries only.
if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
    set(_gentest_assertion_headers_no_rtti FALSE)
else()
    set(_gentest_assertion_headers_no_rtti TRUE)
    list(APPEND _gentest_assertion_header_tests no_rtti)
endif()
foreach(_gentest_assertion_header_test IN LISTS _gentest_assertion_header_tests)
    add_executable(gentest_assertion_headers_${_gentest_assertion_header_test}_tests
        ${CMAKE_CURRENT_SOURCE_DIR}/assertion_headers/${_gentest_assertion_header_test}.cpp)
    target_compile_features(gentest_assertion_headers_${_gentest_assertion_header_test}_tests PRIVATE cxx_std_20)
    target_link_libraries(gentest_assertion_headers_${_gentest_assertion_header_test}_tests PRIVATE gentest::gentest)
    add_dependencies(gentest_test_suites gentest_assertion_headers_${_gentest_assertion_header_test}_tests)
    add_test(NAME assertion_headers_${_gentest_assertion_header_test}_pass
        COMMAND gentest_assertion_headers_${_gentest_assertion_header_test}_tests
            --filter=${_gentest_assertion_header_test}/passing/* --fail-on-empty --no-color)
    set_property(TEST assertion_headers_${_gentest_assertion_header_test}_pass APPEND PROPERTY LABELS "public-api;headers")
endforeach()
unset(_gentest_assertion_header_test)
unset(_gentest_assertion_header_tests)
if(_gentest_assertion_headers_no_rtti)
    target_compile_options(gentest_assertion_headers_no_rtti_tests PRIVATE -fno-rtti)
endif()

gentest_add_check_death(
    NAME assertion_headers_throw_forms_fail
    PROG gentest_assertion_headers_throw_forms_tests
    ARGS --filter=throw_forms/failing/* --no-color
    REQUIRED_SUBSTRINGS
        "throw_forms.cpp:2001"
        "caught std::exception: callable expect boom"
        "throw_forms.cpp:2002"
        "caught std::exception: callable assert boom"
        "throw_forms.cpp:2003"
        "caught std::exception: invoked lambda boom"
        "throw_forms.cpp:2004"
        "but no exception was thrown"
        "throw_forms.cpp:2005"
        "throw_forms.cpp:2006")
gentest_add_check_death(
    NAME assertion_headers_fmt_location_fail
    PROG gentest_assertion_headers_fmt_location_tests
    ARGS --filter=fmt_location/failing/* --no-color
    REQUIRED_SUBSTRINGS
        "fmt_location.cpp:1001"
        "lower expect 1"
        "fmt_location.cpp:1002"
        "lower expect_true 2"
        "fmt_location.cpp:1003"
        "lower expect_eq 3"
        "fmt_location.cpp:1004"
        "lower expect_ne 4"
        "fmt_location.cpp:1005"
        "lower require 5"
        "fmt_location.cpp:1006"
        "lower require_eq 6"
        "fmt_location.cpp:1007"
        "lower require_ne 7"
        "fmt_location.cpp:1008"
        "upper EXPECT_TRUE 8"
        "fmt_location.cpp:1009"
        "upper EXPECT_EQ 9"
        "fmt_location.cpp:1010"
        "upper EXPECT_NE 10"
        "fmt_location.cpp:1011"
        "upper ASSERT_TRUE 11"
        "fmt_location.cpp:1012"
        "upper ASSERT_EQ 12"
        "fmt_location.cpp:1013"
        "upper ASSERT_NE 13"
        "fmt_location.cpp:1014"
        "runtime format 14")
set_property(TEST
        assertion_headers_throw_forms_fail
        assertion_headers_fmt_location_fail
    APPEND PROPERTY LABELS "public-api;headers")
if(_gentest_assertion_headers_no_rtti)
    gentest_add_check_death(
        NAME assertion_headers_no_rtti_fail
        PROG gentest_assertion_headers_no_rtti_tests
        ARGS --filter=no_rtti/failing/* --no-color
        REQUIRED_SUBSTRINGS
            "no_rtti.cpp:3001"
            "but caught std::exception: expect mismatch"
            "no_rtti.cpp:3002"
            "but caught std::exception: assert mismatch")
    set_property(TEST assertion_headers_no_rtti_fail APPEND PROPERTY LABELS "public-api;headers")
endif()
unset(_gentest_assertion_headers_no_rtti)

# gentest/record_cbor.h must compile with exceptions disabled. The optional
# cbor_tags dependency is replaced by a stand-in encoder header here; the real
# adapter is covered by GENTEST_ENABLE_RECORDING_ADAPTER_TESTS.
add_executable(gentest_assertion_headers_record_cbor_noexceptions
    ${CMAKE_CURRENT_SOURCE_DIR}/assertion_headers/record_cbor_noexceptions.cpp)
target_compile_features(gentest_assertion_headers_record_cbor_noexceptions PRIVATE cxx_std_20)
target_include_directories(gentest_assertion_headers_record_cbor_noexceptions BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/assertion_headers/stubs)
target_link_libraries(gentest_assertion_headers_record_cbor_noexceptions PRIVATE gentest::gentest)
# _HAS_EXCEPTIONS=0 keeps the Microsoft standard library usable for every
# frontend, including clang++ targeting it with -fno-exceptions.
target_compile_options(gentest_assertion_headers_record_cbor_noexceptions
    PRIVATE
        $<$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>:/EHs-c->
        $<$<NOT:$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>>:-fno-exceptions>)
target_compile_definitions(gentest_assertion_headers_record_cbor_noexceptions PRIVATE _HAS_EXCEPTIONS=0)
add_dependencies(gentest_test_suites gentest_assertion_headers_record_cbor_noexceptions)
add_test(NAME assertion_headers_record_cbor_noexceptions COMMAND gentest_assertion_headers_record_cbor_noexceptions)
set_property(TEST assertion_headers_record_cbor_noexceptions APPEND PROPERTY LABELS "public-api;headers;reporting")

# A lambda-expression handed to a statement macro would never be called, so the
# macros reject it at compile time. Drive the compiler directly to observe the
# diagnostic; variant 4 is the control that must compile.
if(NOT CMAKE_CROSSCOMPILING AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    set(_gentest_probe_includes
        "$<LIST:FILTER,$<TARGET_PROPERTY:gentest_assertion_headers_throw_forms_tests,INCLUDE_DIRECTORIES>,EXCLUDE,^$>")
    separate_arguments(_gentest_probe_flags NATIVE_COMMAND "${CMAKE_CXX_FLAGS}")
    if(CMAKE_OSX_SYSROOT)
        list(APPEND _gentest_probe_flags -isysroot "${CMAKE_OSX_SYSROOT}")
    endif()
    set(_gentest_probe_args
        ${_gentest_probe_flags}
        -std=c++20
        -fsyntax-only
        "$<LIST:TRANSFORM,${_gentest_probe_includes},PREPEND,-I>"
        ${CMAKE_CURRENT_SOURCE_DIR}/assertion_headers/uncalled_lambda_rejected.cpp)
    set(_gentest_probe_macros EXPECT_NO_THROW ASSERT_NO_THROW EXPECT_THROW ASSERT_THROW)
    foreach(_gentest_probe_variant RANGE 0 3)
        list(GET _gentest_probe_macros ${_gentest_probe_variant} _gentest_probe_macro)
        gentest_add_check_death(
            NAME assertion_headers_uncalled_lambda_rejected_${_gentest_probe_macro}
            PROG ${CMAKE_CXX_COMPILER}
            NO_EMULATOR
            ARGS ${_gentest_probe_args} -DGENTEST_PROBE_VARIANT=${_gentest_probe_variant}
            REQUIRED_SUBSTRING "${_gentest_probe_macro} executes its argument as a statement, so this lambda-expression would never be called")
        set_property(TEST assertion_headers_uncalled_lambda_rejected_${_gentest_probe_macro}
            APPEND PROPERTY LABELS "public-api;headers")
    endforeach()
    add_test(NAME assertion_headers_uncalled_lambda_control
        COMMAND ${CMAKE_CXX_COMPILER} ${_gentest_probe_args} -DGENTEST_PROBE_VARIANT=4
        COMMAND_EXPAND_LISTS)
    set_property(TEST assertion_headers_uncalled_lambda_control APPEND PROPERTY LABELS "public-api;headers")
    unset(_gentest_probe_args)
    unset(_gentest_probe_flags)
    unset(_gentest_probe_includes)
    unset(_gentest_probe_macro)
    unset(_gentest_probe_macros)
    unset(_gentest_probe_variant)
endif()

add_executable(gentest_narrow_sync_surface_api_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/narrow_sync_surface_api.cpp)
target_compile_features(gentest_narrow_sync_surface_api_tests PRIVATE cxx_std_20)
target_link_libraries(gentest_narrow_sync_surface_api_tests PRIVATE gentest::gentest)
add_dependencies(gentest_test_suites gentest_narrow_sync_surface_api_tests)
add_test(NAME narrow_sync_surface_api COMMAND gentest_narrow_sync_surface_api_tests)
set_property(TEST narrow_sync_surface_api APPEND PROPERTY LABELS "public-api;headers")

add_executable(gentest_run_cases_api_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/run_cases_api.cpp)
target_compile_features(gentest_run_cases_api_tests PRIVATE cxx_std_20)
target_link_libraries(gentest_run_cases_api_tests PRIVATE gentest::gentest)
add_dependencies(gentest_test_suites gentest_run_cases_api_tests)
add_test(NAME run_cases_api COMMAND gentest_run_cases_api_tests)
set_property(TEST run_cases_api APPEND PROPERTY LABELS "public-api;runner")

gentest_add_python_program_test(
    NAME run_cases_list_json_utf8
    PROG gentest_run_cases_api_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_run_cases_list_json_utf8.py)
set_property(TEST run_cases_list_json_utf8 APPEND PROPERTY LABELS "public-api;runner")

add_test(
    NAME codegen_tooling_scripts_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_codegen_tooling_scripts.py)
set_property(TEST codegen_tooling_scripts_contract APPEND PROPERTY LABELS "codegen;scripts")

add_test(
    NAME developer_cycle_benchmark_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_bench_developer_cycle.py)
set_property(TEST developer_cycle_benchmark_contract APPEND PROPERTY LABELS "scripts;benchmark")

add_test(
    NAME native_suite_benchmark_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_bench_native_suite.py)
set_property(TEST native_suite_benchmark_contract APPEND PROPERTY LABELS "scripts;benchmark")

add_test(
    NAME package_metadata_validator_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_validate_package_metadata.py)
set_property(TEST package_metadata_validator_contract APPEND PROPERTY LABELS "package;scripts")

add_test(
    NAME github_release_environment_setup_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_setup_github_release_environment.py)
set_property(TEST github_release_environment_setup_contract APPEND PROPERTY LABELS "package;scripts;github")

add_test(
    NAME github_release_workflow_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_release_workflow.py)
set_property(TEST github_release_workflow_contract APPEND PROPERTY LABELS "package;scripts;github")

add_test(
    NAME source_release_package_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_package_source_release.py)
set_property(TEST source_release_package_contract APPEND PROPERTY LABELS "package;scripts;github")

add_test(
    NAME cmake_fixture_harness_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_cmake_fixture.py)
set_property(TEST cmake_fixture_harness_contract APPEND PROPERTY LABELS "cmake;scripts")

add_test(
    NAME ci_package_lane_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_ci_package_lanes.py)
set_property(TEST ci_package_lane_contract APPEND PROPERTY LABELS "cmake;scripts")

add_test(
    NAME manual_ci_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_manual_ci.py)
set_property(TEST manual_ci_contract APPEND PROPERTY LABELS "scripts;github")

foreach(_gentest_validation_contract IN ITEMS full_ci ci_matrix llvm_tools llvm_dependency_shims package_fixtures fixture_prefix compiler_cache public_module_producer target_command fixture_target_command report_output_isolation tsan_death_tests backend_prerequisite_skips clang_leak_probes validate_local discovery_skip coverage_policy)
    add_test(NAME ${_gentest_validation_contract}_contract
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_${_gentest_validation_contract}.py)
    set_property(TEST ${_gentest_validation_contract}_contract APPEND PROPERTY LABELS "scripts")
endforeach()
unset(_gentest_validation_contract)

add_test(
    NAME analyzer_assertions_contract
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_analyzer_assertions.py)
_gentest_resolve_fmt_target(_gentest_analyzer_fmt_target)
if(NOT _gentest_analyzer_fmt_target)
    message(FATAL_ERROR "gentest analyzer assertion tests require the resolved fmt target")
endif()
set_property(TEST analyzer_assertions_contract APPEND PROPERTY ENVIRONMENT
    "GENTEST_ANALYZER_INCLUDE_DIRS=$<JOIN:$<TARGET_PROPERTY:${_gentest_analyzer_fmt_target},INTERFACE_INCLUDE_DIRECTORIES>,|>")
set_property(TEST analyzer_assertions_contract APPEND PROPERTY LABELS "public-api;scripts")
unset(_gentest_analyzer_fmt_target)

gentest_add_manual_regression(
    TARGET gentest_analyzer_assertion_tests
    SOURCE ${CMAKE_CURRENT_SOURCE_DIR}/regressions/analyzer_assertions.cpp)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # Keep exercising the preprocessor mode that rejected __VA_OPT__.
    target_compile_options(gentest_analyzer_assertion_tests PRIVATE /Zc:preprocessor-)
endif()
add_dependencies(gentest_test_suites gentest_analyzer_assertion_tests)
add_test(NAME analyzer_assertions_runtime COMMAND gentest_analyzer_assertion_tests)
set_tests_properties(analyzer_assertions_runtime PROPERTIES LABELS "public-api")

add_executable(gentest_runner_api_example
    ${CMAKE_CURRENT_SOURCE_DIR}/runner_api_example.cpp)
target_compile_features(gentest_runner_api_example PRIVATE cxx_std_20)
target_link_libraries(gentest_runner_api_example PRIVATE gentest::gentest)
add_dependencies(gentest_test_suites gentest_runner_api_example)
add_test(NAME runner_api_example COMMAND gentest_runner_api_example)
set_property(TEST runner_api_example APPEND PROPERTY LABELS "public-api;runner")

gentest_resolve_test_std(_gentest_test_std_feature _gentest_codegen_std_flag)
unset(_gentest_test_std_feature)
gentest_normalize_std_flag_for_compiler(_gentest_codegen_scan_std_flag "clang++" "${_gentest_codegen_std_flag}")

set(_gentest_default_suites
    unit
    integration
    failing
    skiponly
    fixtures
    readme_fixtures
    templates
    mocking
    ctor
    benchmarks)

set(_gentest_test_suites ${_gentest_default_suites})

# Optionally include libassert integration suite
if(GENTEST_WITH_LIBASSERT)
    list(APPEND _gentest_test_suites libassert)
endif()

foreach(suite IN LISTS _gentest_test_suites)
    gentest_add_suite(${suite})
endforeach()

unset(_gentest_test_suites)

gentest_add_mocks(gentest_header_suite_mocks
    DEFS
        ${CMAKE_CURRENT_SOURCE_DIR}/explicit_header_mocks.hpp
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/explicit_header_suite_mocks"
    HEADER_NAME public/gentest_header_suite_mocks.hpp)

gentest_link_mocks(gentest_mocking_tests PRIVATE gentest_header_suite_mocks)
gentest_link_mocks(gentest_failing_tests PRIVATE gentest_header_suite_mocks)

# Deliberately failing probes are driven by a subprocess contract, not a suite run.
add_executable(gentest_result_correctness_tests result_correctness/cases.cpp result_correctness/cases.hpp support/test_entry.cpp)
target_link_libraries(gentest_result_correctness_tests PRIVATE gentest::gentest gentest_header_suite_mocks)
target_compile_features(gentest_result_correctness_tests PRIVATE cxx_std_20)
target_compile_options(gentest_result_correctness_tests PRIVATE
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Werror=inline-namespace-reopened-noninline>)
gentest_attach_codegen(gentest_result_correctness_tests)
add_dependencies(gentest_test_suites gentest_result_correctness_tests)
gentest_add_python_program_test(NAME result_correctness_contract
    PROG gentest_result_correctness_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_result_correctness.py
    ARGS ${PROJECT_SOURCE_DIR}/cmake/gentest/DiscoverTests.cmake ${CMAKE_COMMAND} ${CMAKE_CTEST_COMMAND} "${_gentest_host_supervisor}")
gentest_add_python_program_test(NAME measured_failure_outcomes
    PROG gentest_result_correctness_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_measured_failure_outcomes.py
    ARGS "$<BOOL:${GENTEST_ENABLE_ALLURE_TESTS}>")
set_tests_properties(measured_failure_outcomes PROPERTIES LABELS "public-api;runner;reporting")
set_tests_properties(result_correctness_contract PROPERTIES LABELS "public-api;runner;reporting;cmake")

add_executable(gentest_fixture_lifetime_tests regressions/fixture_lifetime.hpp support/test_entry.cpp)
target_link_libraries(gentest_fixture_lifetime_tests PRIVATE gentest::gentest gentest_header_suite_mocks)
target_compile_features(gentest_fixture_lifetime_tests PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_fixture_lifetime_tests)
add_dependencies(gentest_test_suites gentest_fixture_lifetime_tests)
gentest_add_python_program_test(NAME fixture_lifetime_contract
    PROG gentest_fixture_lifetime_tests
    SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_fixture_lifetime.py)

add_executable(gentest_failure_diagnostics_tests diagnostics/cases.cpp diagnostics/cases.hpp support/test_entry.cpp)
target_link_libraries(gentest_failure_diagnostics_tests PRIVATE gentest::gentest gentest_header_suite_mocks)
target_compile_features(gentest_failure_diagnostics_tests PRIVATE cxx_std_20)
gentest_attach_codegen(gentest_failure_diagnostics_tests)
add_dependencies(gentest_test_suites gentest_failure_diagnostics_tests)
gentest_add_python_program_test(NAME failure_diagnostics_contract
    PROG gentest_failure_diagnostics_tests SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_failure_diagnostics.py)
set_tests_properties(failure_diagnostics_contract PROPERTIES LABELS "public-api;runner;reporting")

add_executable(gentest_matcher_proxy_tests matcher_proxy.cpp)
target_link_libraries(gentest_matcher_proxy_tests PRIVATE gentest::gentest)
target_compile_features(gentest_matcher_proxy_tests PRIVATE cxx_std_20)
add_dependencies(gentest_test_suites gentest_matcher_proxy_tests)
add_test(NAME matcher_proxy_contract COMMAND gentest_matcher_proxy_tests)
set_tests_properties(matcher_proxy_contract PROPERTIES LABELS "public-api;runner")

# Regression for #260: a codegen-attached static library linked whole-archive
# into a codegen-attached executable. Both targets own generated registration
# slot 0, so each slot-0 registrar must still register only its own cases.
set(_gentest_linked_codegen_whole_archive "${CMAKE_LINK_LIBRARY_USING_WHOLE_ARCHIVE_SUPPORTED}")
if(DEFINED CMAKE_CXX_LINK_LIBRARY_USING_WHOLE_ARCHIVE_SUPPORTED)
    set(_gentest_linked_codegen_whole_archive "${CMAKE_CXX_LINK_LIBRARY_USING_WHOLE_ARCHIVE_SUPPORTED}")
endif()
if(_gentest_linked_codegen_whole_archive)
    add_library(gentest_linked_codegen_lib STATIC linked_codegen/lib_cases.cpp linked_codegen/lib_cases.hpp)
    target_link_libraries(gentest_linked_codegen_lib PUBLIC gentest::gentest)
    target_compile_features(gentest_linked_codegen_lib PUBLIC cxx_std_20)
    gentest_attach_codegen(gentest_linked_codegen_lib)

    add_executable(gentest_linked_codegen_tests linked_codegen/exe_cases.cpp linked_codegen/exe_cases.hpp)
    target_link_libraries(gentest_linked_codegen_tests
        PRIVATE
            gentest::gentest_main
            "$<LINK_LIBRARY:WHOLE_ARCHIVE,gentest_linked_codegen_lib>")
    target_compile_features(gentest_linked_codegen_tests PRIVATE cxx_std_20)
    gentest_attach_codegen(gentest_linked_codegen_tests)
    add_dependencies(gentest_test_suites gentest_linked_codegen_tests)

    gentest_add_check_inventory(
        NAME gentest_linked_codegen_targets
        PROG gentest_linked_codegen_tests
        EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/linked_codegen.list)
    set_property(TEST gentest_linked_codegen_targets APPEND PROPERTY LABELS "codegen;headers")
else()
    message(STATUS "gentest: skipping gentest_linked_codegen_targets (linker lacks WHOLE_ARCHIVE support)")
endif()
unset(_gentest_linked_codegen_whole_archive)
# Generated fixture support must also compile when a helper has no callers in
# this registration unit; clang-cl /W4 /WX diagnoses such internal functions.
target_compile_options(gentest_failing_tests PRIVATE
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Werror=unneeded-internal-declaration>)
if(TARGET ${PROJECT_NAME}_libassert_tests)
    gentest_link_mocks(${PROJECT_NAME}_libassert_tests PRIVATE gentest_header_suite_mocks)
endif()

# Optional generated helpers must be warning-free in both fixture and plain suites.
# Keep this gate in test builds so downstream warning policies remain their own.
foreach(_warning_target IN ITEMS gentest_runtime gentest_unit_tests gentest_fixtures_tests gentest_failing_tests)
    target_compile_options(${_warning_target} PRIVATE
        $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Werror=unused-template>)
endforeach()
target_compile_options(gentest_runtime PRIVATE
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Werror=unused-function -Werror=unused-private-field>)

# Concurrency target (no default add_test to avoid suite-wide failure)
gentest_add_suite(concurrency TARGET ${PROJECT_NAME}_concurrency_tests NO_CTEST)
gentest_link_mocks(${PROJECT_NAME}_concurrency_tests PRIVATE gentest_header_suite_mocks)

# Outcome semantics target (no default add_test; contains deliberate FAIL/XPASS cases)
gentest_add_suite(outcomes TARGET ${PROJECT_NAME}_outcomes_tests NO_CTEST)

# Coroutine async target (no default add_test; contains deliberate BLOCKED cases)
gentest_add_suite(async TARGET ${PROJECT_NAME}_async_tests NO_CTEST)

# Compile the public walkthrough in the default build and lint compilation database.
gentest_add_suite(async_examples TARGET ${PROJECT_NAME}_async_examples_tests
    CASES "${PROJECT_SOURCE_DIR}/examples/async/cases.cpp")

# Slow coroutine live-renderer demo target (no default suite add_test; intended for terminal inspection)
gentest_add_suite(async_live_slow TARGET ${PROJECT_NAME}_async_live_slow_tests NO_CTEST)

# Generated registrations and mocks land in user translation units, so they must
# never declare reserved identifiers ([lex.name]: names containing "__", or
# starting with "_" plus an uppercase letter, or with "_" at global scope).
# Compile the default codegen'd suites (including the generated header mocks)
# and the async suites (async lookup helpers) with Clang's reserved-identifier
# diagnostic promoted to an error. The macro subgroup stays off: fetched fmt
# headers are not system headers and deliberately define
# _LIBCPP_REMOVE_TRANSITIVE_INCLUDES.
foreach(suite IN LISTS _gentest_default_suites ITEMS async async_examples)
    target_compile_options(${PROJECT_NAME}_${suite}_tests PRIVATE
        $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wreserved-identifier -Werror=reserved-identifier -Wno-reserved-macro-identifier>)
endforeach()

# Benchmark-only target: collect all suite translation units into one target so
# gentest_codegen sees many authored slots in a single invocation (useful for
# profiling/benchmarking internal codegen parallelism).
#
# Note: This target is *not* meant to be compiled/linked as a single binary,
# because mock registry generation is per-target and requires all mocked types
# to be visible before including `gentest/mock.h` in each TU. Suites may define
# mocked types in different TUs, which breaks compilation when merged.
#
# Build `gentest_codegen_parallel_bench` (custom target below) to run only the
# codegen step.
set(_gentest_codegen_parallel_bench_suites
    ${_gentest_default_suites}
    concurrency
    outcomes
    async)
if(GENTEST_WITH_LIBASSERT)
    list(APPEND _gentest_codegen_parallel_bench_suites libassert)
endif()

set(_gentest_codegen_parallel_bench_sources "")
foreach(suite IN LISTS _gentest_codegen_parallel_bench_suites)
    list(APPEND _gentest_codegen_parallel_bench_sources ${CMAKE_CURRENT_SOURCE_DIR}/${suite}/cases.cpp)
endforeach()

add_library(gentest_codegen_parallel_bench_obj OBJECT EXCLUDE_FROM_ALL ${_gentest_codegen_parallel_bench_sources})

target_link_libraries(gentest_codegen_parallel_bench_obj PRIVATE gentest_main)
if(GENTEST_WITH_LIBASSERT)
    if(TARGET libassert-lib)
        target_link_libraries(gentest_codegen_parallel_bench_obj PRIVATE libassert-lib)
    elseif(TARGET libassert::assert)
        target_link_libraries(gentest_codegen_parallel_bench_obj PRIVATE libassert::assert)
    else()
        message(FATAL_ERROR "libassert not found for gentest_codegen_parallel_bench_obj")
    endif()
endif()
gentest_link_mocks(gentest_codegen_parallel_bench_obj PRIVATE gentest_header_suite_mocks)

gentest_resolve_test_std(_gentest_parallel_bench_std_feature _gentest_parallel_bench_codegen_std_arg)
target_compile_features(gentest_codegen_parallel_bench_obj PRIVATE ${_gentest_parallel_bench_std_feature})
target_include_directories(gentest_codegen_parallel_bench_obj PRIVATE
    ${PROJECT_SOURCE_DIR}/include
    ${CMAKE_CURRENT_SOURCE_DIR})

gentest_attach_codegen(gentest_codegen_parallel_bench_obj
    OUTPUT_DIR ${CMAKE_CURRENT_BINARY_DIR}/codegen_parallel_bench
    CLANG_ARGS
        ${_gentest_parallel_bench_codegen_std_arg}
        -I${PROJECT_SOURCE_DIR}/include
        -I${CMAKE_CURRENT_SOURCE_DIR})
unset(_gentest_parallel_bench_codegen_std_arg)
unset(_gentest_parallel_bench_std_feature)

# User-facing benchmark target: run only the code generation step for the
# multi-TU bench.
get_target_property(_gentest_codegen_parallel_bench_dep gentest_codegen_parallel_bench_obj GENTEST_CODEGEN_DEP_TARGET)
add_custom_target(gentest_codegen_parallel_bench
    DEPENDS ${_gentest_codegen_parallel_bench_dep})
unset(_gentest_codegen_parallel_bench_dep)

unset(_gentest_codegen_parallel_bench_sources)
unset(_gentest_codegen_parallel_bench_suites)
unset(_gentest_default_suites)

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
        "REQUIRED_SUBSTRINGS=[ FAIL ] async/fixture/local_unresumable_teardown/00_async_never|cannot resume async test; suspended at tests/async/cases.cpp|local async fixture teardown should report after unresumable body|async-local-unresumable-teardown-marker")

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

gentest_add_check_counts(
    NAME async_inventory
    PROG $<TARGET_FILE:${PROJECT_NAME}_async_tests>
    LIST
    CASES 104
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

if(WIN32 AND GENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS)
    set_tests_properties(
        concurrency_fail_single_death
        concurrency_skip_no_context_death
        concurrency_xfail_no_context_death
        concurrency_multi_noadopt_death
        concurrency_adopted_expect_pass_death
        concurrency_adopted_fmt_expect_pass_death
        concurrency_adopted_expect_fail_death
        concurrency_adopted_assert_death
        concurrency_adopted_expect_throw_death
        concurrency_adopted_fail_death
        concurrency_adopted_skip_death
        concurrency_adopted_xfail_death
        concurrency_adopted_mock_expectation_death
        concurrency_adopted_mock_mode_death
        concurrency_adopted_mock_handle_mutation_death
        concurrency_adopted_mock_closed_context_death
        concurrency_adopted_mock_unexpected_call_death
        concurrency_stop_callback_expect_death
        async_fail_fast_cancel_released_context_aborts
        PROPERTIES DISABLED "$<CONFIG:Debug>")
endif()

gentest_detect_thread_sanitizer(_gentest_tests_have_tsan)
if(_gentest_tests_have_tsan)
    add_test(NAME tsan_death_tests_enabled COMMAND ${Python3_EXECUTABLE}
        ${PROJECT_SOURCE_DIR}/scripts/check_tsan_death_tests.py --build-dir ${CMAKE_BINARY_DIR}
        --config $<CONFIG> --ctest ${CMAKE_CTEST_COMMAND})
    set_property(TEST tsan_death_tests_enabled APPEND PROPERTY LABELS "concurrency;scripts")
endif()
unset(_gentest_tests_have_tsan)

if(NOT GENTEST_CODEGEN_EXECUTABLE AND NOT GENTEST_CODEGEN_TARGET AND NOT TARGET gentest_codegen)
    message(FATAL_ERROR
        "tests: no gentest code generator available (gentest_codegen). "
        "Configure with -DGENTEST_BUILD_CODEGEN=ON or -DGENTEST_CODEGEN_EXECUTABLE=<path>.")
endif()

_gentest_resolve_codegen_backend(
    TARGET tests
    OUT_CODEGEN_TARGET _gentest_codegen_target
    OUT_CODEGEN_EXECUTABLE _gentest_codegen_prog)

_gentest_collect_cross_codegen_clang_args(_gentest_codegen_cross_target_arg)
set(_gentest_codegen_public_include_args
    -I${PROJECT_SOURCE_DIR}/include
    -I${CMAKE_CURRENT_SOURCE_DIR})
gentest_append_public_dependency_include_args(_gentest_codegen_public_include_args "${CMAKE_BINARY_DIR}")
_gentest_collect_common_codegen_system_include_args(_gentest_codegen_system_include_args)
set(_gentest_codegen_direct_clang_args
    ${_gentest_codegen_cross_target_arg}
    ${_gentest_codegen_scan_std_flag}
    ${_gentest_codegen_public_include_args}
    ${_gentest_codegen_system_include_args})
set(_gentest_codegen_direct_cxx_language_clang_args
    ${_gentest_codegen_cross_target_arg}
    -x
    c++
    ${_gentest_codegen_scan_std_flag}
    ${_gentest_codegen_public_include_args}
    ${_gentest_codegen_system_include_args})

function(_gentest_add_proof_test name source)
    add_executable(${name} ${source})
    target_include_directories(${name} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${name} PRIVATE gentest_runtime)
    target_compile_features(${name} PRIVATE cxx_std_20)
    add_test(NAME ${name} COMMAND ${name})
    set_property(TEST ${name} APPEND PROPERTY LABELS "proof")
endfunction()

_gentest_add_proof_test(
    gentest_proof_api_context_adopt_copy_contract
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/adopt_copy_contract_red.cpp)
_gentest_add_proof_test(
    gentest_proof_api_context_event_chronology
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/event_chronology_red.cpp)
_gentest_add_proof_test(
    gentest_proof_api_context_log_capture
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/log_capture_red.cpp)
_gentest_add_proof_test(
    gentest_proof_api_context_log_sinks
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/log_sinks_red.cpp)
_gentest_add_proof_test(
    gentest_proof_api_context_expect_throw_std_exception
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/expect_throw_std_exception_red.cpp)
_gentest_add_proof_test(
    gentest_proof_api_context_header_isolation
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/header_isolation_red.cpp)
_gentest_add_proof_test(
    gentest_proof_api_assertions_header_isolation
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/api_context/assertions_header_isolation_red.cpp)

if(NOT CMAKE_CROSSCOMPILING AND CMAKE_SYSTEM_NAME STREQUAL "Linux")
    add_test(NAME elf_runtime_loader_import_name COMMAND ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_elf_loader_identity.py
        "${CMAKE_CXX_COMPILER}" "${CMAKE_COMMAND}" "${CMAKE_OBJDUMP}"
        "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckRuntimeLoaderIdentity.cmake")
    set_tests_properties(elf_runtime_loader_import_name PROPERTIES LABELS "runtime")
endif()

if(NOT GENTEST_RUNTIME_SHARED AND NOT CMAKE_CROSSCOMPILING AND (WIN32 OR APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(_runtime_postfix "$<TARGET_PROPERTY:gentest_runtime,$<UPPER_CASE:$<CONFIG>>_POSTFIX>")
    add_test(NAME static_runtime_loader_identity COMMAND "${CMAKE_COMMAND}"
        "-DCONSUMER=$<TARGET_FILE:gentest_proof_api_context_log_sinks>"
        "-DRUNTIME=$<TARGET_FILE:gentest_runtime>"
        "-DRUNTIME_DIR=$<TARGET_FILE_DIR:gentest_runtime>"
        "-DEXPECTED_ARCHIVE=${CMAKE_STATIC_LIBRARY_PREFIX}gentest_runtime${_runtime_postfix}${CMAKE_STATIC_LIBRARY_SUFFIX}"
        "-DOBJDUMP=${CMAKE_OBJDUMP}"
        -DSTATIC_RUNTIME=ON
        -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckRuntimeLoaderIdentity.cmake")
    set_tests_properties(static_runtime_loader_identity PROPERTIES LABELS "runtime")
endif()

add_executable(
    gentest_proof_measured_call_phase_body_timing
    ${CMAKE_CURRENT_SOURCE_DIR}/proofs/measured/call_phase_body_timing_red.cpp)
target_include_directories(
    gentest_proof_measured_call_phase_body_timing
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/include
        ${PROJECT_SOURCE_DIR}/src)
target_link_libraries(gentest_proof_measured_call_phase_body_timing PRIVATE gentest_runtime)
target_compile_features(gentest_proof_measured_call_phase_body_timing PRIVATE cxx_std_20)
add_test(NAME gentest_proof_measured_call_phase_body_timing COMMAND gentest_proof_measured_call_phase_body_timing)
set_property(TEST gentest_proof_measured_call_phase_body_timing APPEND PROPERTY LABELS "proof")
gentest_add_cmake_script_test(
    NAME gentest_runner_registry_runtime_hidden
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRunnerRegistryRuntimeHidden.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/runner_registry_runtime_hidden_check"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}")
set_property(TEST gentest_runner_registry_runtime_hidden APPEND PROPERTY LABELS "proof")

set(_gentest_vendored_compile_cxx_flags "${CMAKE_CXX_FLAGS}")
if(CMAKE_BUILD_TYPE)
    string(TOUPPER "${CMAKE_BUILD_TYPE}" _gentest_vendored_compile_build_type)
    string(APPEND _gentest_vendored_compile_cxx_flags " ${CMAKE_CXX_FLAGS_${_gentest_vendored_compile_build_type}}")
    unset(_gentest_vendored_compile_build_type)
endif()
gentest_add_cmake_script_test(
    NAME gentest_vendored_indicators_compile
    NO_EMULATOR
    PROG ${CMAKE_COMMAND}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckVendoredIndicatorsCompile.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/vendored_indicators_compile_check"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}"
        "CXX_COMPILER_ID=${CMAKE_CXX_COMPILER_ID}"
        "CXX_COMPILER_ARG1=${CMAKE_CXX_COMPILER_ARG1}"
        "CXX_COMPILER_TARGET=${CMAKE_CXX_COMPILER_TARGET}"
        "CXX_SYSROOT=${CMAKE_SYSROOT}"
        "CXX_FLAGS=${_gentest_vendored_compile_cxx_flags}")
unset(_gentest_vendored_compile_cxx_flags)

# Lint-only checks for generator
gentest_add_check_exit_code(
    NAME gentest_codegen_check_valid
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/cases.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_namespaced_attrs
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_axis_generators
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_axis_generators.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_parameters_pack
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_parameters_pack.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_fixture_resolution
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_fixture_resolution.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_template_fixture_resolution
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_template_fixture_resolution.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_template_parser_edges
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_template_parser_edges.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_type_quoting_edges
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_type_quoting.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_cmake_script_test(
    NAME gentest_codegen_warns_unknown_preprocessor_condition
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_unknown_condition_warn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan at ${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_unknown_condition_warn.cppm:6"
        "EXPECT_COUNT_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME gentest_codegen_active_elif_unknown_warn
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_active_elif_unknown_warn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan at ${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_active_elif_unknown_warn.cppm:7"
        "EXPECT_COUNT_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME gentest_codegen_supported_preprocessor_condition_no_warning
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_supported_condition_nowarn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "FORBID_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan")

gentest_add_cmake_script_test(
    NAME gentest_codegen_dead_elif_unknown_no_warning
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_dead_elif_unknown_nowarn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "FORBID_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan")

gentest_add_cmake_script_test(
    NAME gentest_codegen_compile_command_condition_warnings
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCompileCommandConditionWarnings.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests/gentest_codegen_compile_command_condition_warnings"
        "GENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}")

gentest_add_cmake_script_test(
    NAME gentest_find_supported_ninja_portability
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFindSupportedNinjaPortability.cmake")

gentest_add_check_death(
    NAME gentest_codegen_mis_scoped_attr_keyword
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "attribute 'death' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/mis_scoped_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mis_scoped_attr_value_keyword
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "attribute 'req(\"REQ-MIS-SCOPED\")' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/mis_scoped_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mis_scoped_attr_unqualified_test
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "attribute 'test(\"smoke/mis_scoped/plain\")' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/mis_scoped_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_mixed_std_first
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_std_first
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_std_first/namespaced_attrs_mixed_std_first.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_std_first/namespaced_attrs_mixed_std_first.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/std_first")

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_mixed_scoped_first
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_scoped_first
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_scoped_first/namespaced_attrs_mixed_scoped_first.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_scoped_first/namespaced_attrs_mixed_scoped_first.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/scoped_first")

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_gentest_first_foreign_after
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_foreign_after
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_foreign_after/namespaced_attrs_gentest_first_foreign_after.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_foreign_after/namespaced_attrs_gentest_first_foreign_after.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/gentest_first_foreign_after")

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_gentest_first_unscoped_foreign
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_unscoped_foreign
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_unscoped_foreign/namespaced_attrs_gentest_first_unscoped_foreign.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_unscoped_foreign/namespaced_attrs_gentest_first_unscoped_foreign.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/gentest_first_unscoped_foreign")

# Codegen rejects the namespace attribute suite("..."), removed in gentest 2.0.0.
# The checks match the two halves of its error message, which contains a ';'.
set(_gentest_suite_removed_head "namespace attribute 'suite' was removed in gentest 2.0.0")
set(_gentest_suite_removed_tail "Name cases with test(\"...\") or split them into separate test executables instead")

gentest_add_cmake_script_test(
    NAME gentest_codegen_namespace_suite_attr_with_trailing_comment
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespace_suite_comment.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=${_gentest_suite_removed_head}|${_gentest_suite_removed_tail} (namespace smoke::suite_comment_backscan)")

gentest_add_cmake_script_test(
    NAME gentest_codegen_namespace_suite_diag_dedup
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespace_suite_diag_dedup.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=${_gentest_suite_removed_tail} (namespace duplicate_scope)|${_gentest_suite_removed_tail} (namespace removed_scope)"
        "EXPECT_COUNT_SUBSTRING=${_gentest_suite_removed_head}"
        "EXPECT_COUNT=2"
        "FORBID_SUBSTRINGS=(namespace foreign_scope)|duplicate gentest namespace attribute")

gentest_add_cmake_script_test(
    NAME gentest_codegen_namespace_suite_mis_scoped_dedup
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespace_suite_diag_dedup.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "EXPECT_RC=1"
        "EXPECT_COUNT_SUBSTRING=attribute 'suite(\"smoke/namespace_diag/plain\")' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
        "EXPECT_COUNT=1")
unset(_gentest_suite_removed_head)
unset(_gentest_suite_removed_tail)

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_unknown_attr
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown gentest attribute 'unknown' (will_fail)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_benchmark_options
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'bench_time(\"supplied\")' requires 'bench_once'"
    ARGS
        --check
        --require-benchmark-api-version=1
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_benchmark_options.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_reject_unsupported_benchmark_api
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unsupported required benchmark API version 2; this generator supports version 1"
    ARGS --check --require-benchmark-api-version=2)

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_duplicate_template_attr
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "duplicate 'template' attribute for the same parameter (duplicate_template_attr)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_template_pack_bare
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "template parameter pack 'Cs' requires parenthesized rows in 'template(Cs, ...)' (template_pack_bare)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_template_nonpack_row
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "non-pack template parameter 'C' does not accept parenthesized rows in 'template(C, ...)' (template_nonpack_row)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_template_parenthesized_nttp_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/template_parenthesized_nttp_ok.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_invalid_template_pack_empty_cells
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 1
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_template_pack_empty_cells.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_baseline_requires_bench
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'baseline' requires 'bench' or 'jitter'"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/baseline_requires_bench.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_unknown_parameters_name
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown parameter name 'missing' in parameters(...)"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_unknown_row_name
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown parameter name 'absent' in parameter_rows(...)"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_unknown_pack_name
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown parameter name 'missing' in parameters_pack(...)"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_duplicate_axis
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameter 'i' has more than one list of values"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_overlap_pack
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameter 'i' is listed more than once"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_range_inconsistent
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_range for 'i' has inconsistent bounds"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_range_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_range not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_range_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_linspace_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_linspace not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_linspace_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_geom_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_geom not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_geom_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_logspace_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "logspace not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_logspace_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

# Generator negative tests for mocks: robust diagnostics
set(_gentest_codegen_discover_mocks_arg --discover-mocks)

gentest_add_check_death(
    NAME gentest_codegen_mock_incomplete_virtual_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "gentest::mock<T>: target type is incomplete"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/incomplete_virtual_ref.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_virtual_defined_in_cpp_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/virtual_defined_in_cpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_cpp_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_cpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_header_main_tu_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/header_main_tu.hpp
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_cu_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_cu.cu
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_cpp_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_cpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_cppm_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_cppm.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_cu_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 1
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_cu.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_noext_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_noext.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_mpp_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_mpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_emit_header_main_tu_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu/mock_emit_header_main_tu.gentest.h
        --mock-registry
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_registry.hpp
        --mock-impl
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_impl.hpp
        --mock-domain-registry-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_registry__domain_0000_header.hpp
        --mock-domain-impl-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_impl__domain_0000_header.hpp
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/header_main_tu.hpp
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})

if(WIN32)
    gentest_add_cmake_script_test(
        NAME gentest_codegen_mock_cross_root_include_windows
        NO_EMULATOR
        PROG ${_gentest_codegen_prog}
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMockCrossRootInclude.cmake"
        DEFINES
            "BUILD_ROOT=${CMAKE_BINARY_DIR}"
            "PROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "TESTS_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
            "CROSS_TARGET_ARG=${_gentest_codegen_cross_target_arg}")
endif()

gentest_add_cmake_script_test(
    NAME gentest_codegen_mock_symlink_include
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMockSymlinkInclude.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}"
        "PROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "CROSS_TARGET_ARG=${_gentest_codegen_cross_target_arg}")

gentest_add_check_death(
    NAME gentest_codegen_mock_anonymous_namespace_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "cannot mock a type in an anonymous namespace"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/anonymous_namespace_type.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_local_class_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "cannot mock a local class"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/local_class.cpp
        --
        ${_gentest_codegen_direct_clang_args})
# The native mock class is named `mock`; a mocked method of that name cannot be generated.
gentest_add_check_death(
    NAME gentest_codegen_mock_method_named_mock_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "cannot mock a method named 'mock' (mockname::Framework::mock)"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock/mock_method_named_mock.gentest.h
        --mock-registry
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_registry.hpp
        --mock-impl
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_impl.hpp
        --mock-domain-registry-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_registry__domain_0000_header.hpp
        --mock-domain-impl-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_impl__domain_0000_header.hpp
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/method_named_mock.hpp
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})
set_property(TEST gentest_codegen_mock_method_named_mock_msg APPEND PROPERTY LABELS "codegen")
unset(_gentest_codegen_discover_mocks_arg)

# Generator negative tests for fixtures: disallow member tests on suite/global under strict mode
gentest_add_check_death(
    NAME gentest_codegen_fixture_suite_member_illegal
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "suite fixtures cannot declare member tests"
    ENV_VARS GENTEST_STRICT_FIXTURE=1
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/suite_member_test.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_fixture_global_member_illegal
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "global fixtures cannot declare member tests"
    ENV_VARS GENTEST_STRICT_FIXTURE=1
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/global_member_test.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_fixture_namespace_scope
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "fixture 'outer_a::inner::SharedFx' is not in an ancestor namespace"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/namespace_scope.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_async_multiple_shared_fixtures
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "async tests may depend on at most one suite/global fixture parameter"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/async_multiple_shared_fixtures.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_top_level_suite_fixture
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'fixture(suite)' requires an enclosing named namespace to derive a suite path"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/top_level_suite_fixture.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_fixture_attr_removed
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'fixtures(...)' was removed; infer fixtures from function parameters instead"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/fixtures_attribute_removed.cpp
        --
        ${_gentest_codegen_direct_clang_args})

# Label codegen/clang-tooling checks so valgrind workflows can exclude them by default.
set_tests_properties(
    gentest_codegen_check_valid
    gentest_codegen_check_namespaced_attrs
    gentest_codegen_check_axis_generators
    gentest_codegen_check_parameters_pack
    gentest_codegen_check_template_fixture_resolution
    gentest_codegen_mis_scoped_attr_keyword
    gentest_codegen_mis_scoped_attr_value_keyword
    gentest_codegen_mis_scoped_attr_unqualified_test
    gentest_codegen_namespace_suite_attr_with_trailing_comment
    gentest_codegen_namespace_suite_diag_dedup
    gentest_codegen_namespace_suite_mis_scoped_dedup
    gentest_codegen_check_invalid_unknown_attr
    gentest_codegen_check_invalid_duplicate_template_attr
    gentest_codegen_check_invalid_template_pack_bare
    gentest_codegen_check_invalid_template_nonpack_row
    gentest_codegen_check_template_parenthesized_nttp_ok
    gentest_codegen_check_invalid_template_pack_empty_cells
    gentest_codegen_baseline_requires_bench
    gentest_codegen_invalid_axis_unknown_parameters_name
    gentest_codegen_invalid_axis_unknown_pack_name
    gentest_codegen_invalid_axis_unknown_row_name
    gentest_codegen_invalid_axis_duplicate_axis
    gentest_codegen_invalid_axis_overlap_pack
    gentest_codegen_invalid_axis_range_inconsistent
    gentest_codegen_invalid_axis_range_unsupported
    gentest_codegen_invalid_axis_linspace_unsupported
    gentest_codegen_invalid_axis_geom_unsupported
    gentest_codegen_invalid_axis_logspace_unsupported
    gentest_codegen_mock_incomplete_virtual_msg
    gentest_codegen_mock_virtual_defined_in_cpp_msg
    gentest_codegen_mock_nonvirtual_defined_in_cpp_msg
    gentest_codegen_mock_header_main_tu_ok
    gentest_codegen_mock_nonvirtual_defined_in_cu_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_cpp_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_cppm_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_cu_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_noext_ok
    gentest_codegen_mock_nonvirtual_defined_in_included_mpp_ok
    gentest_codegen_mock_emit_header_main_tu_ok
    gentest_codegen_mock_anonymous_namespace_msg
    gentest_codegen_mock_local_class_msg
    gentest_codegen_fixture_suite_member_illegal
    gentest_codegen_fixture_global_member_illegal
    gentest_codegen_fixture_namespace_scope
    gentest_codegen_top_level_suite_fixture
    gentest_codegen_fixture_attr_removed
    PROPERTIES LABELS "codegen")

if(WIN32)
    set_property(TEST gentest_codegen_mock_cross_root_include_windows APPEND PROPERTY LABELS "codegen")
endif()
set_property(TEST gentest_codegen_mock_symlink_include APPEND PROPERTY LABELS "codegen")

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
        FAIL 6
        SKIP 0)

    # The raw suite run is expected to fail due to failing tests
    set_tests_properties(libassert PROPERTIES WILL_FAIL TRUE)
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

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Regressions.cmake)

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
    NAME regression_measured_calibration_cap
    PROG $<TARGET_FILE:gentest_regression_runner_selection_reports>
    EXPECT_RC 0
    ARGS calibration-cap)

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

# Constructor exception handling across fixture lifetimes
gentest_add_check_death(
    NAME fixture_ctor_ephemeral_member
    PROG ${PROJECT_NAME}_ctor_tests
    REQUIRED_SUBSTRING "unexpected std::exception: ephemeral-ctor"
    ARGS --run=ctor/ephemeral_member)

gentest_add_check_death(
    NAME fixture_ctor_free_fixtures
    PROG ${PROJECT_NAME}_ctor_tests
    REQUIRED_SUBSTRING "unexpected std::exception: free-fx-ctor"
    ARGS --run=ctor/free_fixtures)

gentest_add_check_death(
    NAME fixture_ctor_suite_shared
    PROG ${PROJECT_NAME}_ctor_tests
    REQUIRED_SUBSTRING "fixture construction threw std::exception: suite-ctor"
    ARGS --run=ctor/suite)

gentest_add_check_death(
    NAME fixture_ctor_global_shared
    PROG ${PROJECT_NAME}_ctor_tests
    REQUIRED_SUBSTRING "fixture construction threw std::exception: global-ctor"
    ARGS --run=ctor/global)
# The 'ctor' suite intentionally contains failing tests; mark its raw run as WILL_FAIL
set_tests_properties(ctor PROPERTIES WILL_FAIL TRUE)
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

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/GentestCmakeFixtureTests.cmake")
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/FixturePrefix.cmake")

function(_gentest_add_python_configure_failure_test name source_dir required_substring label)
    # Keep helper fixture roots compact so nested CMake/Ninja scratch paths stay under
    # Windows toolchain path limits even when the outer checkout path is long.
    string(MD5 _gentest_helper_build_hash
        "${name}|${source_dir}|${CMAKE_CURRENT_SOURCE_DIR}/scripts/cmake_fixture.py")
    string(SUBSTRING "${_gentest_helper_build_hash}" 0 12 _gentest_helper_build_suffix)
    set(_gentest_helper_build_root "${CMAKE_CURRENT_BINARY_DIR}/cmh_${_gentest_helper_build_suffix}")

    add_test(NAME ${name}
        COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/scripts/cmake_fixture.py
            configure-fails
            --cmake-command "${CMAKE_COMMAND}"
            --source-dir "${source_dir}"
            --build-root "${_gentest_helper_build_root}"
            --generator "${CMAKE_GENERATOR}"
            --generator-platform "${CMAKE_GENERATOR_PLATFORM}"
            --generator-toolset "${CMAKE_GENERATOR_TOOLSET}"
            --toolchain-file "${CMAKE_TOOLCHAIN_FILE}"
            --make-program "${CMAKE_MAKE_PROGRAM}"
            --c-compiler "${CMAKE_C_COMPILER}"
            --cxx-compiler "${CMAKE_CXX_COMPILER}"
            --llvm-dir "${LLVM_DIR}"
            --clang-dir "${Clang_DIR}"
            --build-type "${CMAKE_BUILD_TYPE}"
            --required-substring "${required_substring}")

    set_tests_properties(${name} PROPERTIES LABELS "${label}")
    gentest_reuse_fetched_fmt_sources(${name})
    set_property(TEST ${name} APPEND PROPERTY SKIP_REGULAR_EXPRESSION "GENTEST_SKIP_TEST:")
endfunction()

_gentest_add_cmake_helper_test(
    gentest_llvm_sdk_compatibility
    ${PROJECT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckLlvmSdk.cmake
    "cmake;codegen")

_gentest_add_cmake_helper_test(
    gentest_fixture_prefix_compilers
    ${PROJECT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/cmake/scripts/CheckFixturePrefixCompilers.cmake
    "cmake;package")

_gentest_add_python_configure_failure_test(
    gentest_codegen_output_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_output_collision
    "OUTPUT manifest/single-TU mode was removed"
    cmake)

_gentest_add_python_configure_failure_test(
    gentest_codegen_no_scan_sources
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_no_scan_sources
    "no C++ translation units, module units, or annotated headers found to scan"
    cmake)
set_property(TEST gentest_codegen_no_scan_sources APPEND PROPERTY LABELS "codegen")

_gentest_add_python_configure_failure_test(
    gentest_codegen_genex_sources_rejected
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_genex_sources
    "generator-expression SOURCES entries are not supported"
    cmake)
set_property(TEST gentest_codegen_genex_sources_rejected APPEND PROPERTY LABELS "codegen")

_gentest_add_python_configure_failure_test(
    gentest_codegen_output_genex_rejected
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_output_genex
    "OUTPUT manifest/single-TU mode was removed"
    cmake)
set_property(TEST gentest_codegen_output_genex_rejected APPEND PROPERTY LABELS "codegen")

set(_gentest_discover_tests_config "")
if(CMAKE_CONFIGURATION_TYPES)
    set(_gentest_discover_tests_config "Debug")
endif()

_gentest_add_cmake_helper_test(
    gentest_discover_tests_smoke
    ${PROJECT_SOURCE_DIR}/tests/cmake/discover_tests
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckDiscoverTests.cmake
    cmake
    "-DGENTEST_SUPERVISE_EXECUTABLE=${_gentest_host_supervisor}"
    -DGENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS=${GENTEST_SKIP_WINDOWS_DEBUG_DEATH_TESTS}
    -DBUILD_CONFIG=${_gentest_discover_tests_config})

unset(_gentest_discover_tests_config)

_gentest_add_cmake_helper_test(
    gentest_discover_tests_strict_selection
    ${PROJECT_SOURCE_DIR}/tests/cmake/discover_tests
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckDiscoverTestsStrictSelection.cmake
    cmake)

gentest_add_fixture_prefix_test(
    CLANG
    gentest_header_declaration_registration
    ${PROJECT_SOURCE_DIR}/tests/cmake/header_declaration_registration
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckHeaderDeclarationRegistration.cmake
    cmake
    -DREGISTRATION_GROUP=CORE)
set(_gentest_header_registration_tests gentest_header_declaration_registration)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" OR WIN32)
    # GCC/MSVC deliberately build their own runtime with a different ABI.
    _gentest_add_cmake_helper_test(
        gentest_header_declaration_registration_compilers
        ${PROJECT_SOURCE_DIR}/tests/cmake/header_declaration_registration
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckHeaderDeclarationRegistration.cmake
        cmake
        -DREGISTRATION_GROUP=COMPILERS)
    list(APPEND _gentest_header_registration_tests gentest_header_declaration_registration_compilers)
endif()

# Account for both Ninja actions and codegen's internal workers. Every nested
# build, including expected-failure commands, inherits the same fixed budget.
set_tests_properties(${_gentest_header_registration_tests} PROPERTIES PROCESSORS 2)
foreach(_gentest_registration_test IN LISTS _gentest_header_registration_tests)
    set_property(TEST ${_gentest_registration_test} APPEND PROPERTY LABELS "codegen;headers")
    set_property(TEST ${_gentest_registration_test} APPEND PROPERTY ENVIRONMENT
        "CMAKE_BUILD_PARALLEL_LEVEL=2"
        "GENTEST_HELPER_BUILD_PARALLEL_LEVEL=2"
        "GENTEST_CODEGEN_JOBS=2")
endforeach()
unset(_gentest_header_registration_tests)
unset(_gentest_registration_test)

_gentest_add_cmake_helper_test(
    gentest_tu_header_case_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/tu_header_case_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckTuHeaderCaseCollision.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_tu_header_case_collision APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_generated_artifact_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/generated_artifact_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckGeneratedArtifactCollision.cmake
    cmake
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_generated_artifact_collision APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_multi_config_compdb
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMultiConfigCompdb.cmake
    "cmake;codegen;multiconfig")

gentest_add_fixture_prefix_test(
    CLANG
    gentest_multi_config_explicit_mock_late_link
    ${PROJECT_SOURCE_DIR}/tests/cmake/explicit_mock_target_surface
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMultiConfigExplicitMocks.cmake
    "cmake;multiconfig")

_gentest_add_cmake_helper_test(
    gentest_tu_register_symbol_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/tu_register_symbol_collision
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckTuRegisterSymbolCollision.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_tu_register_symbol_collision APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_resource_dir_from_compdb_compiler
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenResourceDirFromCompdbCompiler.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_resource_dir_from_compdb_compiler APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    DEFAULT
    gentest_codegen_incremental_dependencies
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_incremental_deps
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenIncrementalDependencies.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_incremental_dependencies APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_incremental_discovery
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckIncrementalDiscovery.cmake
    cmake)
set_property(TEST gentest_codegen_incremental_discovery APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_incremental_discovery_pch
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckIncrementalDiscoveryPch.cmake
    cmake)
set_property(TEST gentest_codegen_incremental_discovery_pch APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_nested_incremental_dependencies
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_nested_incremental_deps
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenNestedIncrementalDependencies.cmake
    cmake)
set_property(TEST gentest_codegen_nested_incremental_dependencies APPEND PROPERTY LABELS "codegen")

set(_gentest_fixture_build_config "")
if(CMAKE_CONFIGURATION_TYPES)
    set(_gentest_fixture_build_config "Debug")
endif()
set(_gentest_expect_public_modules OFF)
if(GENTEST_PUBLIC_MODULES_TOOLCHAIN_SUPPORTED)
    set(_gentest_expect_public_modules ON)
endif()

# Codegen regression fixtures build in-tree against the main runtime and the
# in-tree gentest_codegen. A construct that codegen mishandles fails the main
# test build; each test below then runs the fixture binary and checks what it
# registered.
function(_gentest_add_codegen_regression target fixture)
    set(options TESTS)
    set(one_value_args MOCK_HEADER)
    set(multi_value_args SOURCES)
    cmake_parse_arguments(PARSE_ARGV 2 _gentest_cgr "${options}" "${one_value_args}" "${multi_value_args}")

    set(_gentest_cgr_dir "${CMAKE_CURRENT_SOURCE_DIR}/codegen_regressions/${fixture}")
    list(TRANSFORM _gentest_cgr_SOURCES PREPEND "${_gentest_cgr_dir}/")
    add_executable(${target} ${_gentest_cgr_SOURCES})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_include_directories(${target} PRIVATE "${_gentest_cgr_dir}")
    if(_gentest_cgr_MOCK_HEADER)
        gentest_add_mocks(${target}_mocks
            DEFS
                "${_gentest_cgr_dir}/mock_defs.hpp"
            OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/${target}_mocks"
            HEADER_NAME "public/${_gentest_cgr_MOCK_HEADER}")
        gentest_link_mocks(${target} PRIVATE ${target}_mocks)
    endif()
    if(_gentest_cgr_TESTS)
        target_link_libraries(${target} PRIVATE gentest::gentest_main)
        gentest_attach_codegen(${target})
    endif()
    add_dependencies(gentest_test_suites ${target})
endfunction()

_gentest_add_codegen_regression(gentest_cgr_template_template_scope_bindings template_template_scope_bindings
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_template_template_scope_bindings_builds
    PROG gentest_cgr_template_template_scope_bindings
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_template_template_scope_bindings.list)
set_property(TEST gentest_codegen_template_template_scope_bindings_builds APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_mock_defaulted_template_ctor mock_defaulted_template_ctor
    TESTS
    MOCK_HEADER defaulted_template_ctor_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_mock_defaulted_template_ctor_builds
    PROG gentest_cgr_mock_defaulted_template_ctor
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_mock_defaulted_template_ctor.list)
set_property(TEST gentest_codegen_mock_defaulted_template_ctor_builds APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_codegen_module_cpp_source_builds
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCmakeFixtureBuild.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DTARGET_NAME=cpp_source_module_tests
    -DEXPECT_PUBLIC_MODULES=${_gentest_expect_public_modules}
    -DBUILD_CONFIG=${_gentest_fixture_build_config})
set_property(TEST gentest_codegen_module_cpp_source_builds APPEND PROPERTY LABELS "codegen;modules")

_gentest_add_codegen_regression(gentest_cgr_mock_template_template_pack_direct_expect mock_template_template_pack_direct_expect
    MOCK_HEADER template_template_pack_direct_expect_mocks.hpp
    SOURCES main.cpp)
gentest_add_check_exit_code(
    NAME gentest_codegen_mock_template_template_pack_direct_expect_runs
    PROG gentest_cgr_mock_template_template_pack_direct_expect
    EXPECT_RC 0)
set_property(TEST gentest_codegen_mock_template_template_pack_direct_expect_runs APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_mock_unnamed_template_template mock_unnamed_template_template
    TESTS
    MOCK_HEADER mock_unnamed_template_template_mocks.hpp
    SOURCES cases.cpp cases.hpp)
# The case calls the mock without an expectation; only its registration is checked.
gentest_add_check_counts(
    NAME gentest_codegen_mock_unnamed_template_template_builds
    PROG gentest_cgr_mock_unnamed_template_template
    LIST
    CASES 1)
set_property(TEST gentest_codegen_mock_unnamed_template_template_builds APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_mock_defaulted_template_ctor_macro mock_defaulted_template_ctor_macro
    TESTS
    MOCK_HEADER defaulted_template_ctor_macro_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_mock_defaulted_template_ctor_macro_builds
    PROG gentest_cgr_mock_defaulted_template_ctor_macro
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_mock_defaulted_template_ctor_macro.list)
set_property(TEST gentest_codegen_mock_defaulted_template_ctor_macro_builds APPEND PROPERTY LABELS "codegen")

# traits.cpp static_asserts the generated constructor's noexcept trait, so the
# check is the build itself; its main() calls the mock outside a test context.
_gentest_add_codegen_regression(gentest_cgr_mock_template_template_ctor_traits mock_template_template_ctor_traits
    MOCK_HEADER template_template_ctor_traits_mocks.hpp
    SOURCES traits.cpp)
add_test(NAME gentest_codegen_mock_template_template_ctor_traits_builds
    COMMAND ${CMAKE_COMMAND} -E sha256sum $<TARGET_FILE:gentest_cgr_mock_template_template_ctor_traits>)
set_tests_properties(gentest_codegen_mock_template_template_ctor_traits_builds PROPERTIES LABELS "cmake;codegen")

# Native mock runtime and generated-mock shape regressions. The fixtures build
# with the main test build; the checks run their cases.
_gentest_add_codegen_regression(gentest_cgr_mock_method_identity mock_method_identity
    TESTS
    MOCK_HEADER mock_method_identity_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_method_identity_runs
    PROG gentest_cgr_mock_method_identity
    PASS 3 FAIL 0 SKIP 0)
gentest_add_check_death(
    NAME gentest_codegen_mock_method_identity_foreign_signature
    PROG gentest_cgr_mock_method_identity
    REQUIRED_SUBSTRING "was configured for a different method signature"
    ARGS --include-death --run=fixture/mock_method_identity/foreign_signature_death)

_gentest_add_codegen_regression(gentest_cgr_mock_generated_shapes mock_generated_shapes
    TESTS
    MOCK_HEADER mock_generated_shapes_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_generated_shapes_runs
    PROG gentest_cgr_mock_generated_shapes
    PASS 4 FAIL 0 SKIP 0)

_gentest_add_codegen_regression(gentest_cgr_mock_argument_shapes mock_argument_shapes
    TESTS
    MOCK_HEADER mock_argument_shapes_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_argument_shapes_runs
    PROG gentest_cgr_mock_argument_shapes
    PASS 3 FAIL 0 SKIP 0)
gentest_add_check_death(
    NAME gentest_codegen_mock_argument_shapes_text_mismatch
    PROG gentest_cgr_mock_argument_shapes
    REQUIRED_SUBSTRING "argument[0] mismatch for ::fixture::Text::label: expected \"expected\", got \"actual\""
    ARGS --include-death --run=fixture/mock_argument_shapes/text_mismatch_death)

_gentest_add_codegen_regression(gentest_cgr_mock_actions_results mock_actions_results
    TESTS
    MOCK_HEADER mock_actions_results_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_actions_results_runs
    PROG gentest_cgr_mock_actions_results
    PASS 5 FAIL 0 SKIP 0)
# A call that cannot produce a result terminates; the reason must be printed first.
gentest_add_check_death(
    NAME gentest_codegen_mock_actions_results_reference_without_action
    PROG gentest_cgr_mock_actions_results
    REQUIRED_SUBSTRING "gentest: no action is configured for ::fixture::Factory::slot, and no result can be produced: the method returns a reference"
    ARGS --include-death --run=fixture/mock_actions_results/reference_without_action_death)
gentest_add_check_death(
    NAME gentest_codegen_mock_actions_results_unexpected_reference_call
    PROG gentest_cgr_mock_actions_results
    REQUIRED_SUBSTRING "gentest: unexpected call to ::fixture::Factory::slot, and no result can be produced: the method returns a reference"
    ARGS --include-death --run=fixture/mock_actions_results/unexpected_reference_call_death)
gentest_add_check_death(
    NAME gentest_codegen_mock_actions_results_unexpected_value_call
    PROG gentest_cgr_mock_actions_results
    REQUIRED_SUBSTRING "gentest: unexpected call to ::fixture::Factory::make_token, and no result can be produced: the method returns a type that is not default-constructible"
    ARGS --include-death --run=fixture/mock_actions_results/unexpected_value_call_death)
set_property(TEST
    gentest_codegen_mock_method_identity_runs
    gentest_codegen_mock_method_identity_foreign_signature
    gentest_codegen_mock_generated_shapes_runs
    gentest_codegen_mock_argument_shapes_runs
    gentest_codegen_mock_argument_shapes_text_mismatch
    gentest_codegen_mock_actions_results_runs
    gentest_codegen_mock_actions_results_reference_without_action
    gentest_codegen_mock_actions_results_unexpected_reference_call
    gentest_codegen_mock_actions_results_unexpected_value_call
    APPEND PROPERTY LABELS "codegen")

# The deleted declaration must not be registered.
_gentest_add_codegen_regression(gentest_cgr_deleted_annotated_case deleted_annotated_case
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_deleted_annotated_case_builds
    PROG gentest_cgr_deleted_annotated_case
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_deleted_annotated_case.list)
set_property(TEST gentest_codegen_deleted_annotated_case_builds APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_member_operator_template_keyword member_operator_template_keyword
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_member_operator_template_keyword_builds
    PROG gentest_cgr_member_operator_template_keyword
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_member_operator_template_keyword.list)
set_property(TEST gentest_codegen_member_operator_template_keyword_builds APPEND PROPERTY LABELS "codegen")

# Constructs from the discovery/render review: reference returns of
# non-copyable and abstract types, a global-namespace fixture type, fixture
# parameters typed by bound template parameters, member templates with
# qualified template arguments, escaped string parameters and literal axes.
_gentest_add_codegen_regression(gentest_cgr_discovery_render_regressions discovery_render_regressions
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_discovery_render_regressions_builds
    PROG gentest_cgr_discovery_render_regressions
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_discovery_render_regressions.list)
set_property(TEST gentest_codegen_discovery_render_regressions_builds APPEND PROPERTY LABELS "codegen")

gentest_add_cmake_script_test(
    NAME gentest_codegen_check_cmake_fixture_build_build_config
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCmakeFixtureBuild.cmake"
    DEFINES
        "PROG=${_gentest_codegen_prog}"
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/cmake_fixture_build_config_check"
        "GENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cmake/cmake_fixture_build_config"
        "TARGET_NAME=cmake_fixture_build_config"
        "GENERATOR=Ninja Multi-Config"
        "BUILD_CONFIG=Release"
        "C_COMPILER=${CMAKE_C_COMPILER}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}")
set_property(TEST gentest_codegen_check_cmake_fixture_build_build_config APPEND PROPERTY LABELS "cmake;codegen")

# Config-dependent target and source compile definitions must reach codegen for
# the active configuration only; cases.hpp/cases.cpp #error if both are seen.
set(_gentest_cgr_genex_dir "${CMAKE_CURRENT_SOURCE_DIR}/codegen_regressions/genex_compile_definitions")
_gentest_add_codegen_regression(gentest_cgr_genex_compile_definitions genex_compile_definitions
    SOURCES cases.cpp cases.hpp)
target_link_libraries(gentest_cgr_genex_compile_definitions PRIVATE gentest::gentest_main)
target_compile_definitions(gentest_cgr_genex_compile_definitions PRIVATE
    $<$<CONFIG:Debug>:GENTEST_TARGET_DEBUG=1>
    $<$<CONFIG:Release>:GENTEST_TARGET_RELEASE=1>)
set_source_files_properties(${_gentest_cgr_genex_dir}/cases.cpp PROPERTIES
    COMPILE_DEFINITIONS "$<$<CONFIG:Debug>:GENTEST_SOURCE_DEBUG=1>;$<$<CONFIG:Release>:GENTEST_SOURCE_RELEASE=1>")
set(_gentest_cgr_genex_clang_args -std=c++20 "-I${PROJECT_SOURCE_DIR}/include")
gentest_append_public_dependency_include_args(_gentest_cgr_genex_clang_args "${CMAKE_BINARY_DIR}")
gentest_attach_codegen(gentest_cgr_genex_compile_definitions
    SOURCES ${_gentest_cgr_genex_dir}/cases.cpp
    CLANG_ARGS ${_gentest_cgr_genex_clang_args})
gentest_add_check_inventory(
    NAME gentest_codegen_genex_compile_definitions
    PROG gentest_cgr_genex_compile_definitions
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_genex_compile_definitions.list)
set_property(TEST gentest_codegen_genex_compile_definitions APPEND PROPERTY LABELS "codegen")
unset(_gentest_cgr_genex_dir)
unset(_gentest_cgr_genex_clang_args)


gentest_add_cmake_script_test(
    NAME gentest_codegen_template_option_removed
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTemplateOptionRemoved.cmake"
    DEFINES
        "PROG=${_gentest_codegen_prog}"
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/template_option_removed_check"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}")
set_property(TEST gentest_codegen_template_option_removed APPEND PROPERTY LABELS "cmake;codegen")

unset(_gentest_fixture_build_config)

_gentest_add_cmake_helper_test(
    gentest_codegen_tu_depfile_aggregation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTuDepfileAggregation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_tu_depfile_aggregation APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_depfile_write_failure
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTuDepfileAggregation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DMODE=write_failure)
set_property(TEST gentest_codegen_depfile_write_failure APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_tu_depfile_escaped_paths
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTuDepfileAggregation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DMODE=escaped_paths)
set_property(TEST gentest_codegen_tu_depfile_escaped_paths APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_cli_validation_warnings
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCliValidationWarnings.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_cli_validation_warnings APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_legacy_manifest_mode_removed
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckLegacyManifestModeRemoved.cmake
    cmake
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_legacy_manifest_mode_removed APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_mock_manifest_split
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMockManifestSplit.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_mock_manifest_split APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_mock_registration_manifest
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockRegistrationManifest.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_module_mock_registration_manifest APPEND PROPERTY LABELS "codegen;modules")

gentest_add_fixture_prefix_test(
    DEFAULT
    gentest_codegen_artifact_protocol_direct_invocation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckArtifactProtocolDirectInvocation.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_artifact_protocol_direct_invocation APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_response_file_expansion
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenResponseFileExpansion.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_response_file_expansion APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_synthetic_compdb_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSyntheticFallback.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_synthetic_compdb_fallback APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_axis_generators
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_axis_generators.cpp
    -DEXPECT_CASE_COUNT=45
    "-DREQUIRED_SUBSTRINGS=return ::range_many(1);;return ::range_descending_int(5);;return ::range_descending_int(3);;return ::range_descending_int(1);;return ::range_step_zero_int(1);;return ::range_step_zero_int(2);;return ::range_step_zero_int(3);;return ::range_float_many(0);;return ::range_float_many(0.25);;return ::range_float_many(0.5);;return ::range_float_descending(1);;return ::range_float_descending(0.75);;return ::range_float_descending(0.5);;return ::linspace_many(0.25);;return ::linspace_many_int(1);;return ::linspace_many_int(3);;return ::linspace_many_int(5);;return ::geom_many(8);;return ::geom_many_float(1.5);;return ::geom_many_float(3);;return ::geom_many_float(6);;return ::logspace_many(1000);;return ::logspace_many_int(1);;return ::logspace_many_int(2);;return ::logspace_many_int(4);;return ::logspace_many_int(8);;.name = \"smoke/axis_generators/logspace_many(0.10000000000000001)\"")
set_property(TEST gentest_codegen_emit_axis_generators APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_narrow_sync_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_simple.cpp
    -DEXPECT_CASE_COUNT=2
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/registration_runtime.h\";;.name = \"narrow/simple/mixed_metadata\";;.owner = \"headers\""
    "-DREJECTED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\"")
set_property(TEST gentest_codegen_emit_narrow_sync_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_narrow_local_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_local.cpp
    -DEXPECT_CASE_COUNT=4
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/fixture_storage.h\";;gentest_run_with_local_teardown(;;return typed<long>();"
    "-DREJECTED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\";;gentest_async_local_teardown_guard;;_bench_state();;fmt::")
set_property(TEST gentest_codegen_emit_narrow_local_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_async_full_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_async.cpp
    -DEXPECT_CASE_COUNT=1
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\";;.is_async = true")
set_property(TEST gentest_codegen_emit_async_full_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_measured_full_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_measured.cpp
    -DEXPECT_CASE_COUNT=2
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\";;.is_benchmark = true;;.is_jitter = true")
set_property(TEST gentest_codegen_emit_measured_full_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_mock_full_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DDISCOVER_MOCKS=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_mock.cpp
    -DEXPECT_CASE_COUNT=1
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\"")
set_property(TEST gentest_codegen_emit_mock_full_preamble APPEND PROPERTY LABELS "codegen;headers;mocks")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_parameters_pack
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_parameters_pack.cpp
    -DEXPECT_CASE_COUNT=6
    "-DREJECTED_SUBSTRINGS=#include \"gentest/detail/generated_runtime.h\";;bench_phase()"
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/registration_runtime.h\";;return pack_rows(1, 2);;return pack_rows(3, 4);;return pack_mixed(10, 20, 7);;return pack_mixed(30, 40, 8);;.name = \"smoke/parameters_pack/mixed(10, 20, 7)\"")
set_property(TEST gentest_codegen_emit_parameters_pack APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_fixture_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_fixture_resolution.cpp
    -DEXPECT_CASE_COUNT=2
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/generated_runtime.h\";;gentest_init_fixture(fx0_, \"smoke::fixture_resolution::LocalFixture\");;gentest_init_shared_fixture(fx0_, ::gentest::detail::SharedFixtureScope::Suite, \"smoke/fixture_resolution\", \"smoke::fixture_resolution::SharedSuiteFixture\")"
    "-DREJECTED_SUBSTRINGS=#include \"gentest/detail/fixture_runtime.h\";;#include \"gentest/detail/registry_runtime.h\"")
set_property(TEST gentest_codegen_emit_fixture_resolution APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_template_fixture_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_template_fixture_resolution.cpp
    -DEXPECT_CASE_COUNT=2)
set_property(TEST gentest_codegen_emit_template_fixture_resolution APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_template_parser_edges
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_template_parser_edges.cpp
    -DEXPECT_CASE_COUNT=7
    "-DREJECTED_SUBSTRINGS=#include \"gentest/detail/generated_runtime.h\";;bench_phase()"
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/registration_runtime.h\";;return template_parser_template_template<std::list, std::pair<int, std::array<long, 2>>>();;return template_parser_template_template<std::vector, std::pair<int, std::array<long, 2>>>();;return template_parser_type_char<std::pair<int, std::array<long, 2>>, '\\''>();;return template_parser_type_char<std::pair<int, std::array<long, 2>>, '\\n'>();;return template_parser_syntax_sensitive<decltype(\"a,b\"), decltype(\"\\\"edge\\\"\"), std::integral_constant<int, 1> const>();;return template_parser_char_prefixes<u8'c', u'd', U'e', L'f'>();;.name = \"smoke/template_parser_edges/type_char<std::pair<int, std::array<long, 2>>,'\\\\''>\"")
set_property(TEST gentest_codegen_emit_template_parser_edges APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_type_quoting
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_type_quoting.cpp
    -DEXPECT_CASE_COUNT=21
    "-DREQUIRED_SUBSTRINGS=return ::char_params('\\'');;return ::char_params('\\\\');;return ::char16_params(u'D');;return ::char32_params(U'F');;return ::char8_params(u8'C');;return ::utf16_cstr(u\"hello\");;return ::utf32_cstr(U\"Dog\");;return ::utf8_string_view(u8\"beta\");;return ::wchar_params(L'Q');;return ::wide_string_view(L\"Wide\")")
set_property(TEST gentest_codegen_emit_type_quoting APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_env_wrapped_compiler
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenEnvWrappedCompiler.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_env_wrapped_compiler APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_linux_thread_stack_size
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenLinuxThreadStackSize.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_linux_thread_stack_size APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_command_retargeting
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenModuleCommandRetargeting.cmake
    cmake)
set_property(TEST gentest_codegen_module_command_retargeting APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_scoped_traversal
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenScopedTraversal.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_scoped_traversal APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_forced_nonclang_compiler_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenForcedNonclangCompilerFallback.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_forced_nonclang_compiler_fallback APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_explicit_host_clang
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenExplicitHostClang.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_explicit_host_clang APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_cache_resource_dir_isolation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenModuleCacheResourceDirIsolation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_module_cache_resource_dir_isolation APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_public_mock_module_gcc
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicMockModuleGccFailure.cmake
    cmake)
set_property(TEST gentest_public_mock_module_gcc APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_mixed_module_mock_registry
    ${PROJECT_SOURCE_DIR}/tests/cmake/mixed_module_mock_registry
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMixedModuleMockRegistry.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_mixed_module_mock_registry APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_additive_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_additive_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockAdditiveVisibility.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_additive_visibility APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockImportedSibling.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_imported_sibling APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_file_names
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_file_names
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleFileNames.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_file_names APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_file_names_multi_config
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_file_names
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleFileNames.cmake
    "cmake;modules;multiconfig"
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    "-DGENERATOR=Ninja Multi-Config")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_multi_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_multi_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockMultiImportedSibling.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_multi_imported_sibling APPEND PROPERTY LABELS "modules")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ExplicitMockTests.cmake")

_gentest_add_cmake_helper_test(
    gentest_module_pcm_cache_isolation
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_pcm_cache_isolation
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModulePcmCacheIsolation.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_pcm_cache_isolation APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_module_registration_required
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_autodiscovery
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleAutoDiscovery.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_required APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationManifest.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_manifest APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_cross_primary
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_cross_primary
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationCrossPrimary.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_cross_primary APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_multi_config_module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationManifest.cmake
    "modules;codegen;multiconfig"
    "-DGENERATOR=Ninja Multi-Config")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_mock_split
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_mock_split
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationMockSplit.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_mock_split APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_multiline_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_multiline_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMultilineDirectiveFailure.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_multiline_directives APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_same_line_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_same_line_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleSameLineDirectives.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_same_line_directives APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleCppSource.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_cpp_source APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_module_cpp_source_in_tree_codegen
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleCppSource.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DNO_EXPLICIT_CODEGEN=ON)
set_property(TEST gentest_module_cpp_source_in_tree_codegen APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    CLANG
    gentest_module_name_literal_false_match
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleNameLiteralFalseMatch.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_name_literal_false_match APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_header_unit_import_preamble
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_header_unit_import_preamble
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleHeaderUnitImportPreamble.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_header_unit_import_preamble APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_partition_import_shorthand
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_partition_import_shorthand
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModulePartitionImportShorthand.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_partition_import_shorthand APPEND PROPERTY LABELS "modules")

foreach(_generator IN ITEMS "Ninja" "Ninja Multi-Config")
    string(MAKE_C_IDENTIFIER "${_generator}" _id)
    string(TOLOWER "${_id}" _id)
    gentest_add_fixture_prefix_test(
        CLANG
        gentest_module_provider_scan_${_id}
        ${PROJECT_SOURCE_DIR}/tests/cmake/module_provider_scan
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleProviderScan.cmake
        "cmake;modules"
        "-DPROBE_GENERATOR=${_generator}")
endforeach()

_gentest_add_cmake_helper_test(
    gentest_public_module_old_ninja_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/public_module_support_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleSupportFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DFALLBACK_MODE=old_ninja)
set_property(TEST gentest_public_module_old_ninja_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_public_module_missing_scan_deps_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/public_module_support_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleSupportFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DFALLBACK_MODE=missing_scan_deps)
set_property(TEST gentest_public_module_missing_scan_deps_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_clang_scan_deps_program_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckClangScanDepsProgramResolution.cmake
    cmake)
set_property(TEST gentest_clang_scan_deps_program_resolution APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_clang_scan_deps_cached_override_isolation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckClangScanDepsProgramResolution.cmake
    "cmake;modules"
    -DGENTEST_CODEGEN_CLANG_SCAN_DEPS=${CMAKE_CURRENT_BINARY_DIR}/inherited-codegen-scanner
    -DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${CMAKE_CURRENT_BINARY_DIR}/inherited-target-scanner)

_gentest_add_cmake_helper_test(
    gentest_module_fixture_compiler_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleFixtureCompilerResolution.cmake
    cmake)
set_property(TEST gentest_module_fixture_compiler_resolution APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_public_module_gcc_version_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleGccVersionFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_public_module_gcc_version_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_public_module_gcc_tsan_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleGccTsanFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_public_module_gcc_tsan_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_imported_module_runtime
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckImportedModuleRuntime.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_imported_module_runtime APPEND PROPERTY LABELS "modules")

# Reuse the module fixture package when its toolchain is compatible. Both public
# surface checks bring the main host tool; installed-tool consumers still upgrade
# the shared producer when package tests are enabled.
gentest_fixture_prefix_package_args(_gentest_public_module_package_args MODULES)
if(_gentest_public_module_package_args)
    gentest_register_package_fixture(_gentest_public_module_fixture _gentest_public_module_producer_root
        "${PROJECT_SOURCE_DIR}" ${_gentest_public_module_package_args})
else()
    set(_gentest_public_module_producer_root "${CMAKE_CURRENT_BINARY_DIR}/pmp")
    foreach(_gentest_phase IN ITEMS SETUP CLEANUP)
        string(TOLOWER "${_gentest_phase}" _gentest_phase_lower)
        _gentest_add_cmake_helper_test(
            gentest_public_module_producer_${_gentest_phase_lower}
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/PublicModuleProducerFixture.cmake
            modules
            -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
            -DBUILD_ROOT=${_gentest_public_module_producer_root}
            -DPUBLIC_MODULE_PRODUCER_PHASE=${_gentest_phase})
    endforeach()
    set_tests_properties(gentest_public_module_producer_setup PROPERTIES FIXTURES_SETUP gentest_public_module_producer)
    set_tests_properties(gentest_public_module_producer_cleanup PROPERTIES FIXTURES_CLEANUP gentest_public_module_producer)
    set(_gentest_public_module_fixture gentest_public_module_producer)
endif()

_gentest_add_cmake_helper_test(
    gentest_public_module_surface
    ${PROJECT_SOURCE_DIR}/tests/cmake/public_module_surface
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleSurface.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
set_property(TEST gentest_public_module_surface APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_codegen_public_module_imports
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPublicModuleImports.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
set_property(TEST gentest_codegen_public_module_imports APPEND PROPERTY LABELS "codegen")
set_tests_properties(gentest_public_module_surface gentest_codegen_public_module_imports PROPERTIES
    FIXTURES_REQUIRED "${_gentest_public_module_fixture}")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.5 AND NOT CMAKE_CROSSCOMPILING)
    _gentest_add_cmake_helper_test(
        gentest_shared_registration
        ${PROJECT_SOURCE_DIR}/tests/cmake/shared_registration
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSharedRegistration.cmake
        modules
        -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
    set_tests_properties(gentest_shared_registration PROPERTIES FIXTURES_REQUIRED "${_gentest_public_module_fixture}")

    foreach(_mode IN ITEMS headers sources modules)
        _gentest_add_cmake_helper_test(
            gentest_registration_lifecycle_${_mode}
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRegistrationLifecycle.cmake
            codegen
            -DMODE=${_mode}
            -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
        set_tests_properties(gentest_registration_lifecycle_${_mode} PROPERTIES FIXTURES_REQUIRED "${_gentest_public_module_fixture}")
    endforeach()
endif()
unset(_gentest_public_module_package_args)
unset(_gentest_public_module_fixture)
unset(_gentest_public_module_producer_root)
unset(_gentest_phase)
unset(_gentest_phase_lower)

_gentest_add_cmake_helper_test(
    gentest_codegen_compile_command_macro_scan
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCompileCommandMacroScan.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_compile_command_macro_scan APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    CLANG
    gentest_codegen_additive_main_discovery
    ${PROJECT_SOURCE_DIR}/tests/cmake/wrapped_main_discovery
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckWrappedMainDiscovery.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_additive_main_discovery APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_synthetic_compile_context
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSyntheticCompileContext.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_synthetic_compile_context APPEND PROPERTY LABELS "codegen")

foreach(_gentest_driver_mode IN ITEMS g++ cl)
    set(_gentest_driver_suffix "")
    if(_gentest_driver_mode STREQUAL "cl")
        set(_gentest_driver_suffix "_clang_cl")
    endif()
    _gentest_add_cmake_helper_test(
        gentest_codegen_compile_command_delimiter${_gentest_driver_suffix}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCompileCommandDelimiter.cmake
        cmake
        -DDRIVER_MODE=${_gentest_driver_mode})
    set_property(TEST gentest_codegen_compile_command_delimiter${_gentest_driver_suffix} APPEND PROPERTY LABELS "codegen")

    _gentest_add_cmake_helper_test(
        gentest_codegen_fallback_header_semantics${_gentest_driver_suffix}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFallbackHeaderSemantics.cmake
        cmake
        -DDRIVER_MODE=${_gentest_driver_mode})
    set_property(TEST gentest_codegen_fallback_header_semantics${_gentest_driver_suffix} APPEND PROPERTY LABELS "codegen")

    _gentest_add_cmake_helper_test(
        gentest_codegen_function_body_diagnostics${_gentest_driver_suffix}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFunctionBodyDiagnostics.cmake
        cmake
        -DDRIVER_MODE=${_gentest_driver_mode})
    set_property(TEST gentest_codegen_function_body_diagnostics${_gentest_driver_suffix} APPEND PROPERTY LABELS "codegen")
endforeach()
unset(_gentest_driver_suffix)
unset(_gentest_driver_mode)

# Direct-invocation regressions for attribute discovery, axis expansion and
# registration rendering; one scenario per defect.
foreach(_gentest_cdr_scenario IN ITEMS
        omitted_default_argument
        quiet_clang_parse_error
        active_header_imports
        shell_operator_arguments
        attribute_text_scan
        global_fixture_type
        numeric_axes
        string_literal_parameters
        template_fixture_bindings
        display_name_uniqueness
        member_template_arguments
        discarded_results
        death_parameter_transfer
        additive_include_boundary
        placeholder_like_text
        fallback_header_extensions)
    _gentest_add_cmake_helper_test(
        gentest_codegen_discovery_regression_${_gentest_cdr_scenario}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenDiscoveryRegressions.cmake
        cmake
        -DSCENARIO=${_gentest_cdr_scenario})
    set_property(TEST gentest_codegen_discovery_regression_${_gentest_cdr_scenario} APPEND PROPERTY LABELS "codegen")
endforeach()
unset(_gentest_cdr_scenario)

gentest_add_fixture_prefix_test(
    CLANG
    gentest_codegen_header_shared_fixture_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/manifest_header_shared_fixture_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckManifestHeaderSharedFixtureVisibility.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_header_shared_fixture_visibility APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_external_include_module_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenExternalIncludeModuleResolution.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_external_include_module_resolution APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_msvc_modmap_external_module
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenMsvcModmapExternalModule.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_msvc_modmap_external_module APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_provider_driver
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleProviderDriver.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_module_provider_driver APPEND PROPERTY LABELS "codegen")

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    _gentest_add_cmake_helper_test(
        gentest_codegen_module_reuse
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleReuse.cmake
        modules
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
    set_property(TEST gentest_codegen_module_reuse APPEND PROPERTY LABELS "codegen")

    _gentest_add_cmake_helper_test(
        gentest_codegen_module_discovery
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleDiscovery.cmake
        modules
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
    set_property(TEST gentest_codegen_module_discovery APPEND PROPERTY LABELS "codegen")
endif()

# CMake 4.4 supports the clang-cl module scanner for this Windows cross fixture.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.4)
    _gentest_add_cmake_helper_test(
        gentest_codegen_installed_cl_provider_output
        ${PROJECT_SOURCE_DIR}/tests/cmake/module_provider_scan
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstalledClProviderOutput.cmake
        modules
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
    set_property(TEST gentest_codegen_installed_cl_provider_output APPEND PROPERTY LABELS "codegen")
endif()

_gentest_add_cmake_helper_test(
    gentest_codegen_separate_module_flag_strip
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSeparateModuleFlagStrip.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_separate_module_flag_strip APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_scan_deps_joined_module_file
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenScanDepsJoinedModuleFile.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_scan_deps_joined_module_file APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_public_module_detail_hidden
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleDetailHidden.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_public_module_detail_hidden APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_outcome_matrix_stale_junit_guard
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckOutcomeConsistencyMatrixStaleJunit.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_windows_debug_death_skip_gate
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckWindowsDebugDeathSkipGate.cmake
    cmake)
set_property(TEST gentest_windows_debug_death_skip_gate APPEND PROPERTY LABELS "concurrency;platform")

_gentest_add_cmake_helper_test(
    gentest_runtime_shared_context_exports
    ${PROJECT_SOURCE_DIR}/tests/cmake/runtime_shared_context_exports
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRuntimeSharedContextExports.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_runtime_shared_context_exports APPEND PROPERTY LABELS "runtime")

_gentest_add_cmake_helper_test(
    gentest_install_only_codegen_default
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstallOnlyCodegenDefault.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

_gentest_add_cmake_helper_test(
    gentest_codegen_consumer_compile_commands
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenConsumerCompileCommands.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_consumer_compile_commands APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_subproject_consumer_defaults
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSubprojectConsumerDefaults.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

# Exercise ordinary package fallback, including a parent-owned version rejection.
foreach(_gentest_selection_case IN ITEMS
        source_only installed_only installed_then_source mixed_required mixed_quiet
        parent_required parent_quiet parent_reject_required parent_reject_quiet
        parent_reject_basic_required parent_reject_basic_quiet
        parent_component_required parent_component_quiet)
    _gentest_add_cmake_helper_test(
        gentest_source_package_selection_${_gentest_selection_case}
        ${PROJECT_SOURCE_DIR}/tests/cmake/source_package_selection
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSourcePackageSelection.cmake
        cmake
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DCASE=${_gentest_selection_case})
    set_property(TEST gentest_source_package_selection_${_gentest_selection_case} APPEND PROPERTY LABELS "package")
endforeach()
unset(_gentest_selection_case)

_gentest_add_cmake_helper_test(
    gentest_plain_additive_no_module_scan
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPlainTuWrapperNoModuleScan.cmake
    codegen
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

_gentest_add_cmake_helper_test(
    gentest_fmt_version_metadata_guard
    ${PROJECT_SOURCE_DIR}/tests/cmake/fmt_version_metadata_guard
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFmtVersionMetadataGuard.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_long_domain_outputs
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_long_domain_outputs
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockLongDomainOutputs.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_long_domain_outputs APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_scan_include_clang_dir_append
    ${PROJECT_SOURCE_DIR}/tests/cmake/scan_include_clang_dir_append
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckScanIncludeClangDirAppend.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_scan_include_clang_dir_append APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_without_import
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_without_import
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationWithoutImport.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_without_import APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_cross_compile_emulator_serialization
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCrossCompileEmulatorSerialization.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_cross_compile_exit_code_no_emulator
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCrossCompileExitCodeNoEmulator.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_missing_host_codegen_path
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMissingHostCodegenPath.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_coverage_workflow_serial_ctest
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCoverageWorkflowSerialCtest.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_coverage_report_script_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCoverageReportScriptContract.cmake
    contract)
set_property(TEST gentest_coverage_report_script_contract APPEND PROPERTY LABELS "contract" "docs")

_gentest_add_cmake_helper_test(
    gentest_coverage_report_script_smoke
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCoverageReportScriptSmoke.cmake
    contract)
set_property(TEST gentest_coverage_report_script_smoke APPEND PROPERTY LABELS "contract")

_gentest_add_cmake_helper_test(
    gentest_coverage_hygiene_script_smoke
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCoverageHygieneScriptSmoke.cmake
    contract)
set_property(TEST gentest_coverage_hygiene_script_smoke APPEND PROPERTY LABELS "contract")

_gentest_add_cmake_helper_test(
    gentest_measured_report_compare_script_smoke
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMeasuredReportCompareScript.cmake
    contract)
set_property(TEST gentest_measured_report_compare_script_smoke APPEND PROPERTY LABELS "contract")

_gentest_add_cmake_helper_test(
    gentest_diagnostic_workflow_lanes
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckDiagnosticWorkflowLanes.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_clang_tidy_script_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckClangTidyScriptContract.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_clang_tidy_arguments_materialization
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckClangTidyArgumentsMaterialization.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_tidy_context_lease
    ${PROJECT_SOURCE_DIR}/tests/cmake/tidy_context_lease
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckTidyContextLease.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_workflow_action_versions
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckWorkflowActionVersions.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_buildsystems_linux_workflow_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBuildsystemsLinuxWorkflowContract.cmake
    cmake)
set_property(TEST gentest_buildsystems_linux_workflow_contract APPEND PROPERTY LABELS "contract")

_gentest_add_cmake_helper_test(
    gentest_native_buildsystem_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNativeBuildsystemContract.cmake
    cmake)
set_property(TEST gentest_native_buildsystem_contract APPEND PROPERTY LABELS "contract")

_gentest_add_cmake_helper_test(
    gentest_meson_header_fmt_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMesonHeaderFmtFallback.cmake
    cmake)
set_property(TEST gentest_meson_header_fmt_fallback APPEND PROPERTY LABELS "meson")

_gentest_add_cmake_helper_test(
    gentest_meson_wrap_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMesonWrapConsumer.cmake
    cmake)
set_property(TEST gentest_meson_wrap_consumer APPEND PROPERTY LABELS "meson")

_gentest_add_cmake_helper_test(
    gentest_xmake_header_consumer_registration
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckXmakeHeaderConsumerRegistration.cmake
    cmake)
set_property(TEST gentest_xmake_header_consumer_registration APPEND PROPERTY LABELS "xmake")
set_property(TEST gentest_xmake_header_consumer_registration PROPERTY RESOURCE_LOCK "xmake")

_gentest_add_cmake_helper_test(
    gentest_xmake_header_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckXmakeHeaderConsumer.cmake
    cmake)
set_property(TEST gentest_xmake_header_consumer APPEND PROPERTY LABELS "xmake")
set_property(TEST gentest_xmake_header_consumer PROPERTY RESOURCE_LOCK "xmake")

_gentest_add_cmake_helper_test(
    gentest_xmake_module_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckXmakeModuleConsumer.cmake
    cmake)
set_property(TEST gentest_xmake_module_consumer APPEND PROPERTY LABELS "xmake" "modules")
set_property(TEST gentest_xmake_module_consumer PROPERTY RESOURCE_LOCK "xmake")

if(UNIX)
    find_program(_gentest_xmake_root_test_program NAMES xmake)
    if(_gentest_xmake_root_test_program)
        add_test(NAME gentest_xmake_shallow_root_resolution
            COMMAND ${Python3_EXECUTABLE}
                ${CMAKE_CURRENT_SOURCE_DIR}/scripts/check_xmake_root_resolution.py
                ${_gentest_xmake_root_test_program}
                ${PROJECT_SOURCE_DIR})
        set_property(TEST gentest_xmake_shallow_root_resolution APPEND PROPERTY LABELS "xmake")
    endif()
endif()

_gentest_add_cmake_helper_test(
    gentest_xmake_xrepo_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckXmakeXrepoConsumer.cmake
    cmake)
set_property(TEST gentest_xmake_xrepo_consumer APPEND PROPERTY LABELS "xmake")
set_property(TEST gentest_xmake_xrepo_consumer PROPERTY RESOURCE_LOCK "xmake")

_gentest_add_cmake_helper_test(
    gentest_bazel_header_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelHeaderConsumer.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_bazel_module_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelModuleConsumer.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_bazel_bzlmod_consumer
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelBzlmodConsumer.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_bazel_codegen_action_cache
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelCodegenActionCache.cmake
    bazel)

_gentest_add_cmake_helper_test(
    gentest_bazel_exec_tool_staging
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelExecToolStaging.cmake
    contract)
set_property(TEST gentest_bazel_exec_tool_staging APPEND PROPERTY LABELS "bazel")

_gentest_add_cmake_helper_test(
    gentest_bazel_helpers_use_configured_toolchain
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelHelperConfiguredToolchain.cmake
    contract)

_gentest_add_cmake_helper_test(
    gentest_bazel_consumer_support
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelConsumerSupport.cmake
    contract)

_gentest_add_cmake_helper_test(
    gentest_bazel_module_embed_flag_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckBazelModuleEmbedFlagContract.cmake
    contract)
set_property(TEST gentest_bazel_module_embed_flag_contract APPEND PROPERTY LABELS "bazel" "modules" "contract")

_gentest_add_cmake_helper_test(
    gentest_module_doc_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleDocContract.cmake
    contract)
set_property(TEST gentest_module_doc_contract APPEND PROPERTY LABELS "modules" "docs")

_gentest_add_cmake_helper_test(
    gentest_examples_doc_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckExamplesContract.cmake
    contract)
set_property(TEST gentest_examples_doc_contract APPEND PROPERTY LABELS "docs" "examples" "modules")

_gentest_add_cmake_helper_test(
    gentest_syntax_sensitive_regression_fixtures
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSyntaxSensitiveRegressionFixtures.cmake
    contract)
set_property(TEST gentest_syntax_sensitive_regression_fixtures APPEND PROPERTY LABELS "modules" "codegen")

_gentest_add_cmake_helper_test(
    gentest_non_cmake_module_contract
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNonCmakeModuleContract.cmake
    cmake)
set_property(TEST gentest_non_cmake_module_contract APPEND PROPERTY LABELS "contract")

_gentest_add_cmake_helper_test(
    gentest_qemu_workflow_presets
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckQemuWorkflowPresets.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_qemu_toolchain_runtime_root_derivation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckQemuToolchainRuntimeRootDerivation.cmake
    cmake)

_gentest_add_cmake_helper_test(
    gentest_package_workflow_preset
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageWorkflowPreset.cmake
    cmake)
set_property(TEST gentest_package_workflow_preset APPEND PROPERTY LABELS "package")

_gentest_add_cmake_helper_test(
    gentest_vcpkg_manifest_metadata
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckVcpkgManifestMetadata.cmake
    cmake)
set_property(TEST gentest_vcpkg_manifest_metadata APPEND PROPERTY LABELS "package")

_gentest_add_cmake_helper_test(
    gentest_package_consumer_workdir_isolation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumerWorkdirIsolation.cmake
    package
    -DPACKAGE_NAME=${PROJECT_NAME})
set_property(TEST gentest_package_consumer_workdir_isolation APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_package_consumer_executable_path
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumerExecutablePath.cmake
    package
    -DPACKAGE_NAME=${PROJECT_NAME})
set_property(TEST gentest_package_consumer_executable_path APPEND PROPERTY LABELS "modules")

option(GENTEST_ENABLE_PACKAGE_TESTS "Enable install + find_package consumer smoke test (FetchContent)" OFF)
if(GENTEST_ENABLE_PACKAGE_TESTS)
    if(GENTEST_BUILD_CODEGEN AND NOT CMAKE_CROSSCOMPILING AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.3)
        _gentest_add_cmake_helper_test(
            gentest_host_tools_sbom
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckHostToolsSbom.cmake
            package)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
        _gentest_add_cmake_helper_test(
            gentest_relocated_shared_fmt_codegen
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRelocatedSharedFmtCodegen.cmake
            package)
    endif()

    gentest_package_test_producer_args(
        _gentest_package_test_config
        _gentest_package_test_compiler_args
        _gentest_package_test_module_compiler_args)

    set(_gentest_include_only_package_args
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DPACKAGE_TEST_USE_MODULES=OFF
        ${_gentest_package_test_compiler_args})
    _gentest_add_cmake_helper_test(
        gentest_package_consumer_include_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_BUILD_EXAMPLES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_include_only_package_args})
    set_property(TEST gentest_package_consumer_include_only APPEND PROPERTY LABELS "examples")

    if(TARGET gentest_supervise)
        # The relocated consumer uses both host tools from the shared installation.
        gentest_register_package_fixture(_gentest_supervision_fixture _gentest_supervision_root
            "${PROJECT_SOURCE_DIR}" ${_gentest_include_only_package_args} -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF)
        _gentest_add_cmake_helper_test(
            gentest_package_process_supervision
            ${PROJECT_SOURCE_DIR}/tests/downstream/process_supervision
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstalledProcessSupervision.cmake
            package
            ${_gentest_include_only_package_args}
            "-DPACKAGE_PRODUCER_ROOT=${_gentest_supervision_root}")
        set_tests_properties(gentest_package_process_supervision PROPERTIES FIXTURES_REQUIRED "${_gentest_supervision_fixture}")
    endif()

    _gentest_add_cmake_helper_test(
        gentest_package_install_layout
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageInstallLayout.cmake
        package
        -DBUILD_CONFIG=${_gentest_package_test_config})

    # GENTEST_USE_INSTALLED_PACKAGE_HELPER configures against an installed target_install_package.
    _gentest_add_cmake_helper_test(
        gentest_package_installed_helper
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstalledPackageHelper.cmake
        package)

    _gentest_add_cmake_helper_test(
        gentest_third_party_mock_package_consumers
        ${PROJECT_SOURCE_DIR}/tests/cmake/third_party_mock_consumers
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckThirdPartyMockConsumers.cmake
        package
        -DUSE_INSTALLED_GENTEST=ON
        -DREQUIRE_REAL_CONSUMERS=${GENTEST_REQUIRE_THIRD_PARTY_MOCK_CONSUMERS}
        -DREQUIRE_TROMPELOEIL_CONSUMER=${GENTEST_REQUIRE_TROMPELOEIL_MOCK_CONSUMER}
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_legacy_detail_contract
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumerLegacyDetailContract.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_include_only_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_runtime_only_include_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=runtime_only
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_runtime_only_include_only_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=runtime_only
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_double_include_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=double
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_double_include_only_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=double
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_native_codegen APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_runtime_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=runtime_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_runtime_only APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_double
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=double
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_double APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_relwithdebinfo_exact_config
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        -DBUILD_TYPE=RelWithDebInfo
        -DBUILD_CONFIG=RelWithDebInfo
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_relwithdebinfo_exact_config APPEND PROPERTY LABELS "modules" "package")

    # Windows validation has one native configuration: RelWithDebInfo.
    # MinSizeRel remains exercised on Linux/macOS without relabelling a build.
    if(NOT WIN32)
        _gentest_add_cmake_helper_test(
            gentest_package_consumer_minsizerel_exact_config
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
            package
            -DPACKAGE_NAME=${PROJECT_NAME}
            -DCONSUMER_LINK_MODE=main_only
            -DPACKAGE_TEST_USE_MODULES=ON
            -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
            -DBUILD_TYPE=MinSizeRel
            -DBUILD_CONFIG=MinSizeRel
            ${_gentest_package_test_module_compiler_args})
        set_property(TEST gentest_package_consumer_minsizerel_exact_config APPEND PROPERTY LABELS "modules" "package")
    endif()

    if(UNIX AND NOT APPLE)
        find_program(_gentest_package_test_gcc NAMES gcc)
        find_program(_gentest_package_test_gxx NAMES g++)
        if(_gentest_package_test_gcc AND _gentest_package_test_gxx)
            _gentest_add_cmake_helper_test(
                gentest_package_consumer_gcc
                ${PROJECT_SOURCE_DIR}
                ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
                package
                -DPACKAGE_NAME=${PROJECT_NAME}
                -DBUILD_CONFIG=${_gentest_package_test_config}
                -DCONSUMER_LINK_MODE=main_only
                -DPACKAGE_TEST_USE_MODULES=ON
                -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
                -DPACKAGE_TEST_C_COMPILER=${_gentest_package_test_gcc}
                -DPACKAGE_TEST_CXX_COMPILER=${_gentest_package_test_gxx})
            set_property(TEST gentest_package_consumer_gcc APPEND PROPERTY LABELS "modules")
        endif()
        unset(_gentest_package_test_gcc)
        unset(_gentest_package_test_gxx)
    endif()

    unset(_gentest_package_test_config)
    unset(_gentest_package_test_compiler_args)
    unset(_gentest_package_test_module_compiler_args)
endif()

# A fresh run has no CTestCostData.txt, so CTest would start the longest
# sub-build tests in declaration order. Seed their cost (seconds, Linux Debug)
# so they start first; CTest replaces these with measured costs after a run.
# The Bazel, Xmake and Meson consumers are declared last and mostly wait on
# their own fetch and analysis phases, and the native explicit-mock validation
# builds are the longest tests of a cross build. Unseeded, they finish alone
# while the other CTest slots sit idle.
set(_gentest_heavy_test_costs
    gentest_bazel_codegen_action_cache=593
    gentest_header_declaration_registration=500
    gentest_explicit_mock_target_validation_native_additional=308
    gentest_header_declaration_registration_compilers=300
    gentest_explicit_mock_target_install_export=396
    gentest_explicit_mock_target_surface=385
    gentest_module_registration_manifest=348
    gentest_module_cpp_source_in_tree_codegen=327
    gentest_module_registration_cross_primary=299
    gentest_public_module_producer_setup=290
    gentest_module_mock_multi_imported_sibling=284
    gentest_module_mock_imported_sibling=266
    gentest_bazel_bzlmod_consumer=264
    gentest_multi_config_module_registration_manifest=259
    gentest_module_cpp_source=248
    gentest_module_same_line_directives=233
    gentest_mixed_module_mock_registry=225
    gentest_codegen_incremental_dependencies=220
    gentest_module_mock_additive_visibility=215
    gentest_module_partition_import_shorthand=205
    gentest_multi_config_explicit_mock_late_link=195
    gentest_module_name_literal_false_match=190
    gentest_bazel_module_consumer=189
    gentest_explicit_mock_target_validation_native_smoke=185
    gentest_bazel_header_consumer=182
    gentest_codegen_module_cpp_source_builds=176
    gentest_xmake_xrepo_consumer=168
    gentest_codegen_additive_main_discovery=162
    gentest_codegen_header_shared_fixture_visibility=152
    gentest_module_multiline_directives=142
    gentest_module_mock_long_domain_outputs=133
    gentest_package_consumer_include_only=130
    gentest_codegen_artifact_protocol_direct_invocation=127
    gentest_meson_header_fmt_fallback=122
    gentest_runtime_shared_context_exports=114
    gentest_module_registration_without_import=109
    gentest_xmake_module_consumer=92
    gentest_module_header_unit_import_preamble=90
    gentest_xmake_header_consumer=74
    gentest_meson_wrap_consumer=72)
foreach(_gentest_heavy_test IN LISTS _gentest_heavy_test_costs)
    string(REPLACE "=" ";" _gentest_heavy_test "${_gentest_heavy_test}")
    list(GET _gentest_heavy_test 0 _gentest_heavy_test_name)
    list(GET _gentest_heavy_test 1 _gentest_heavy_test_cost)
    if(TEST ${_gentest_heavy_test_name})
        set_tests_properties(${_gentest_heavy_test_name} PROPERTIES COST ${_gentest_heavy_test_cost})
    endif()
endforeach()
unset(_gentest_heavy_test_costs)
unset(_gentest_heavy_test)
unset(_gentest_heavy_test_name)
unset(_gentest_heavy_test_cost)

# Async cases assert wall-clock deadlines (wait_for budgets, CheckNoTimeout
# limits). Under a user-mode emulator, parallel CTest load stretches them past
# those deadlines, so run them alone there.
if(CMAKE_CROSSCOMPILING_EMULATOR)
    get_property(_gentest_directory_tests DIRECTORY PROPERTY TESTS)
    list(FILTER _gentest_directory_tests INCLUDE REGEX "^(async_|regression_async_)")
    if(_gentest_directory_tests)
        set_tests_properties(${_gentest_directory_tests} PROPERTIES RUN_SERIAL TRUE)
    endif()
    unset(_gentest_directory_tests)
endif()

# Local dev workflow: run test suite under valgrind via CTest's MemCheck step.
#
# Notes:
# - This is *much* slower than running plain tests.
# - We exclude some tests by label by default to keep runtime reasonable (override via cache var).
find_program(GENTEST_VALGRIND_COMMAND valgrind)
if(GENTEST_VALGRIND_COMMAND)
    set(GENTEST_VALGRIND_LABEL_EXCLUDE_REGEX "cmake|package|codegen" CACHE STRING
        "CTest label exclude regex for gentest_valgrind (ctest -LE <regex>). Set empty to include everything.")

    set(_gentest_valgrind_cmd ${CMAKE_CTEST_COMMAND} -T MemCheck --output-on-failure)
    if(NOT GENTEST_VALGRIND_LABEL_EXCLUDE_REGEX STREQUAL "")
        # Escape pipes for the build-tool shell so ctest receives 'cmake|foo|bar' rather than interpreting as pipelines.
        string(REPLACE "|" "\\|" _gentest_valgrind_label_exclude_shell "${GENTEST_VALGRIND_LABEL_EXCLUDE_REGEX}")
        list(APPEND _gentest_valgrind_cmd -LE "${_gentest_valgrind_label_exclude_shell}")
    endif()

    add_custom_target(gentest_valgrind
        COMMAND ${_gentest_valgrind_cmd}
        WORKING_DIRECTORY ${CMAKE_BINARY_DIR}
        USES_TERMINAL)

    add_dependencies(gentest_valgrind gentest_test_suites)
    if(TARGET gentest_core_tests)
        add_dependencies(gentest_valgrind gentest_core_tests)
    endif()
    if(TARGET gentest_codegen)
        add_dependencies(gentest_valgrind gentest_codegen)
    endif()

    unset(_gentest_valgrind_cmd)
    unset(_gentest_valgrind_label_exclude_shell)
endif()
