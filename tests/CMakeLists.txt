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

add_executable(gentest_death_watchdog_tests death_supervisor/watchdog.cpp "${PROJECT_SOURCE_DIR}/src/death_watchdog.cpp")
target_compile_features(gentest_death_watchdog_tests PRIVATE cxx_std_20)
target_include_directories(gentest_death_watchdog_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
target_link_libraries(gentest_death_watchdog_tests PRIVATE gentest::notifications Threads::Threads)
if(WIN32)
    target_link_libraries(gentest_death_watchdog_tests PRIVATE shell32)
endif()
add_dependencies(gentest_test_suites gentest_death_watchdog_tests)
add_test(NAME death_watchdog_channel COMMAND gentest_death_watchdog_tests "${CMAKE_CURRENT_BINARY_DIR}/death_watchdog_channel")
set_tests_properties(death_watchdog_channel PROPERTIES LABELS "death;notifications" TIMEOUT 60)

if(TARGET gentest_supervise)
    add_executable(gentest_process_checks process_owner/main.cpp)
    target_link_libraries(gentest_process_checks PRIVATE gentest::process)
    target_include_directories(gentest_process_checks PRIVATE "${PROJECT_SOURCE_DIR}/tools")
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
    add_test(NAME process_owner_killed COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/process_owner/run.py"
        "$<TARGET_FILE:gentest_process_cleanup_checks>" --kill-owner)
    set_tests_properties(process_owner_killed PROPERTIES LABELS "runner" TIMEOUT 60)

    gentest_add_python_program_test(NAME process_supervisor NO_EMULATOR
        PROG gentest_supervise
        SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_process_supervisor.py)
    set_tests_properties(process_supervisor PROPERTIES LABELS "runner" TIMEOUT 60)
endif()

if(TARGET gentest_udp_relay AND TARGET gentest_process)
    add_subdirectory(udp_relay)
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

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/AssertionHeaders.cmake")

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

foreach(_gentest_validation_contract IN ITEMS full_ci ci_matrix llvm_tools llvm_dependency_shims package_fixtures fixture_prefix compiler_cache public_module_producer target_command fixture_target_command report_output_isolation tsan_death_tests backend_prerequisite_skips clang_leak_probes validate_local discovery_skip coverage_policy vendored_cbor_tags)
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

# Many of these cases fail on purpose, so a script runs them and checks what they report.
add_executable(gentest_team_tests team/cases.hpp team/main.cpp)
add_executable(gentest_team_noexceptions_tests team/no_exceptions.hpp support/test_entry.cpp)
target_compile_options(gentest_team_noexceptions_tests PRIVATE
    $<$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>:/EHs-c->
    # skip() still unwinds. Clang on arm64 macOS omits the tables for that by default.
    "$<$<NOT:$<STREQUAL:${CMAKE_CXX_COMPILER_FRONTEND_VARIANT},MSVC>>:-fno-exceptions;-funwind-tables>")
target_compile_definitions(gentest_team_noexceptions_tests PRIVATE FMT_USE_EXCEPTIONS=0 FMT_EXCEPTIONS=0 _HAS_EXCEPTIONS=0)
foreach(_program IN ITEMS gentest_team_tests gentest_team_noexceptions_tests)
    target_link_libraries(${_program} PRIVATE gentest::gentest)
    target_compile_features(${_program} PRIVATE cxx_std_20)
    gentest_attach_codegen(${_program})
    add_dependencies(gentest_test_suites ${_program})
endforeach()
add_library(gentest_team_library MODULE team/library.cpp)
target_compile_features(gentest_team_library PRIVATE cxx_std_20)
add_dependencies(gentest_test_suites gentest_team_library)
if(NOT WIN32)
    # It uses the runtime of the program that loads it. A static runtime is inside that program.
    set_target_properties(gentest_team_tests PROPERTIES ENABLE_EXPORTS ON)
    add_library(gentest_team_late_library MODULE team/late_library.cpp)
    target_compile_features(gentest_team_late_library PRIVATE cxx_std_20)
    target_include_directories(gentest_team_late_library PRIVATE $<TARGET_PROPERTY:gentest::gentest,INTERFACE_INCLUDE_DIRECTORIES>)
    target_compile_definitions(gentest_team_late_library PRIVATE $<TARGET_PROPERTY:gentest::gentest,INTERFACE_COMPILE_DEFINITIONS>)
    target_link_libraries(gentest_team_late_library PRIVATE
        $<IF:$<BOOL:${GENTEST_RUNTIME_SHARED}>,gentest::gentest,gentest_team_tests>)
    add_dependencies(gentest_test_suites gentest_team_late_library)

    target_link_libraries(gentest_team_tests PRIVATE ${CMAKE_DL_LIBS})
    target_link_libraries(gentest_team_noexceptions_tests PRIVATE ${CMAKE_DL_LIBS})
endif()

add_executable(gentest_team_smoke team/standalone.cpp)
target_link_libraries(gentest_team_smoke PRIVATE gentest::gentest)
target_compile_features(gentest_team_smoke PRIVATE cxx_std_20)
if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    target_compile_options(gentest_team_smoke PRIVATE -Wconversion -Wsign-conversion -Wshadow -Werror=conversion -Werror=sign-conversion -Werror=shadow)
endif()
add_dependencies(gentest_test_suites gentest_team_smoke)

# A project that builds gentest itself may set include directories and macros for its own cbor_tags.
add_library(gentest_team_wire_beside_cbor_tags OBJECT ${PROJECT_SOURCE_DIR}/src/team/wire.cpp)
target_compile_features(gentest_team_wire_beside_cbor_tags PRIVATE cxx_std_20)
target_include_directories(gentest_team_wire_beside_cbor_tags PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/team/other_cbor_tags
    $<TARGET_PROPERTY:gentest::gentest,INTERFACE_INCLUDE_DIRECTORIES>)
target_include_directories(gentest_team_wire_beside_cbor_tags SYSTEM PRIVATE ${PROJECT_SOURCE_DIR}/third_party/cbor_tags/include)
target_compile_definitions(gentest_team_wire_beside_cbor_tags PRIVATE
    CBOR_TAGS_DEBUG=1 CBOR_TAGS_STL_ONLY=1 CBOR_TAGS_USE_STD_EXPECTED=1 CBOR_TAGS_USE_STD_REFLECTION=1)
add_dependencies(gentest_test_suites gentest_team_wire_beside_cbor_tags)

# A team starts its own program again, which an emulator doesn't do for it.
if(NOT CMAKE_CROSSCOMPILING AND (WIN32 OR APPLE OR CMAKE_SYSTEM_NAME STREQUAL "Linux"))
    set(_gentest_team_programs $<TARGET_FILE:gentest_team_noexceptions_tests> $<TARGET_FILE:gentest_team_library>)
    if(NOT WIN32)
        list(APPEND _gentest_team_programs $<TARGET_FILE:gentest_team_late_library>)
    endif()
    gentest_add_python_program_test(NAME team_contract
        PROG gentest_team_tests
        SCRIPT ${CMAKE_CURRENT_SOURCE_DIR}/scripts/test_team.py
        ARGS ${_gentest_team_programs})
    set_tests_properties(team_contract PROPERTIES LABELS "public-api;runner;reporting" TIMEOUT 300)
    add_test(NAME team_smoke COMMAND gentest_team_smoke)
    set_tests_properties(team_smoke PROPERTIES LABELS "public-api;runner")
endif()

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
    gentest_attach_codegen(gentest_linked_codegen_lib LINKED_WHOLE_ARCHIVE)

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
    CASES "${PROJECT_SOURCE_DIR}/examples/06_async/cases.cpp")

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

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Concurrency.cmake")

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

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Proofs.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/GeneratorDiagnostics.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/SuiteOutcomes.cmake")

include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/Regressions.cmake)

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Reports.cmake")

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
include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Measurements.cmake")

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

_gentest_add_cmake_helper_test(
    gentest_codegen_target_inputs
    ${PROJECT_SOURCE_DIR}/tests/cmake/codegen_target_inputs
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTargetInputs.cmake
    cmake)
set_property(TEST gentest_codegen_target_inputs APPEND PROPERTY LABELS "codegen")

set(_gentest_fixture_build_config "")
if(CMAKE_CONFIGURATION_TYPES)
    set(_gentest_fixture_build_config "Debug")
endif()
set(_gentest_expect_public_modules OFF)
if(GENTEST_PUBLIC_MODULES_TOOLCHAIN_SUPPORTED)
    set(_gentest_expect_public_modules ON)
endif()

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/GeneratedCases.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/CodegenBuilds.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/ExplicitMockTests.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Modules.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Toolchains.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Downstream.cmake")

include("${CMAKE_CURRENT_SOURCE_DIR}/cmake/registration/Packages.cmake")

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
