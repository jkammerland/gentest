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
