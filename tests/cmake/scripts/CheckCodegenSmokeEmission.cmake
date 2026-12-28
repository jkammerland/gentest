if(NOT DEFINED PROG OR "${PROG}" STREQUAL "")
  message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: PROG not set")
endif()
if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED SOURCE_DIR OR "${SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED SMOKE_SOURCE OR "${SMOKE_SOURCE}" STREQUAL "")
  message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: SMOKE_SOURCE not set")
endif()
if(NOT DEFINED CODEGEN_STD OR "${CODEGEN_STD}" STREQUAL "")
  message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: CODEGEN_STD not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

set(_compdb_root "${BUILD_ROOT}")
if(DEFINED COMPDB_ROOT AND NOT "${COMPDB_ROOT}" STREQUAL "")
  set(_compdb_root "${COMPDB_ROOT}")
endif()

get_filename_component(_smoke_abs "${SOURCE_DIR}/${SMOKE_SOURCE}" ABSOLUTE)
if(NOT EXISTS "${_smoke_abs}")
  message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: missing smoke source '${_smoke_abs}'")
endif()

get_filename_component(_smoke_name "${SMOKE_SOURCE}" NAME_WE)
set(_work_dir "${BUILD_ROOT}/codegen_smoke_emission/${_smoke_name}")
set(_output "${_work_dir}/${_smoke_name}.gentest.h")
file(REMOVE_RECURSE "${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")

set(_codegen_args
  --tu-out-dir "${_work_dir}"
  --tu-header-output "${_output}"
  --compdb "${_compdb_root}"
  "${_smoke_abs}"
  --)
if(DEFINED DISCOVER_MOCKS AND DISCOVER_MOCKS)
  list(PREPEND _codegen_args
    --discover-mocks
    --mock-registry "${_work_dir}/${_smoke_name}_mock_registry.hpp"
    --mock-impl "${_work_dir}/${_smoke_name}_mock_impl.hpp"
    --mock-domain-registry-output "${_work_dir}/${_smoke_name}_mock_registry__domain_0000_header.hpp"
    --mock-domain-impl-output "${_work_dir}/${_smoke_name}_mock_impl__domain_0000_header.hpp")
endif()
if(DEFINED TARGET_ARG AND NOT "${TARGET_ARG}" STREQUAL "")
  list(APPEND _codegen_args "${TARGET_ARG}")
endif()
gentest_make_public_api_include_args(
  _public_include_args
  SOURCE_ROOT "${SOURCE_DIR}"
  INCLUDE_TESTS
  APPLE_SYSROOT)
gentest_normalize_std_flag_for_compiler(_codegen_std "clang++" "${CODEGEN_STD}")
list(APPEND _codegen_args "${_codegen_std}" ${_public_include_args})

gentest_check_run_or_fail(
  COMMAND
    "${PROG}"
    ${_codegen_args}
  STRIP_TRAILING_WHITESPACE)

if(NOT EXISTS "${_output}")
  message(FATAL_ERROR "Expected generated output '${_output}' to exist")
endif()

file(READ "${_output}" _output_text)

if(DEFINED EXPECT_CASE_COUNT AND NOT "${EXPECT_CASE_COUNT}" STREQUAL "")
  set(_case_needle "constexpr std::array<gentest::Case, ${EXPECT_CASE_COUNT}> kCases = {")
  string(FIND "${_output_text}" "${_case_needle}" _case_pos)
  if(_case_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected generated output for '${SMOKE_SOURCE}' to contain '${_case_needle}'.\n"
      "Generated file: ${_output}\n${_output_text}")
  endif()
endif()

foreach(_expected IN LISTS REQUIRED_SUBSTRINGS)
  string(FIND "${_output_text}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected generated output for '${SMOKE_SOURCE}' to contain '${_expected}'.\n"
      "Generated file: ${_output}\n${_output_text}")
  endif()
endforeach()

foreach(_rejected IN LISTS REJECTED_SUBSTRINGS)
  string(FIND "${_output_text}" "${_rejected}" _rejected_pos)
  if(NOT _rejected_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected generated output for '${SMOKE_SOURCE}' not to contain '${_rejected}'.\n"
      "Generated file: ${_output}\n${_output_text}")
  endif()
endforeach()

if(DEFINED EXPECT_COMPILE AND EXPECT_COMPILE)
  if(NOT DEFINED CXX_COMPILER OR "${CXX_COMPILER}" STREQUAL "")
    message(FATAL_ERROR "CheckCodegenSmokeEmission.cmake: CXX_COMPILER must be set when EXPECT_COMPILE=ON")
  endif()

  file(TO_CMAKE_PATH "${_smoke_abs}" _smoke_include)
  file(TO_CMAKE_PATH "${_output}" _output_include)
  set(_compile_source "${_work_dir}/${_smoke_name}.wrapper.cpp")
  file(WRITE "${_compile_source}"
    "#include \"${_smoke_include}\"\n"
    "#include \"${_output_include}\"\n")
  set(_compile_output "${_work_dir}/${_smoke_name}.o")
  gentest_make_compile_only_command_args(
    _compile_command
    COMPILER "${CXX_COMPILER}"
    STD "${CODEGEN_STD}"
    SOURCE "${_compile_source}"
    OBJECT "${_compile_output}"
    INCLUDE_ARGS ${_public_include_args})
  execute_process(
    COMMAND ${_compile_command}
    RESULT_VARIABLE _compile_rc
    OUTPUT_VARIABLE _compile_out
    ERROR_VARIABLE _compile_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  # EXPECT_COMPILE_ERROR names a diagnostic that must reject the output.
  if(DEFINED EXPECT_COMPILE_ERROR AND NOT EXPECT_COMPILE_ERROR STREQUAL "")
    string(FIND "${_compile_out}\n${_compile_err}" "${EXPECT_COMPILE_ERROR}" _position)
    if(_compile_rc EQUAL 0 OR _position EQUAL -1)
      message(FATAL_ERROR
        "Expected generated output for '${SMOKE_SOURCE}' to be rejected with '${EXPECT_COMPILE_ERROR}'.\n"
        "Compiler output:\n${_compile_out}\n${_compile_err}")
    endif()
  elseif(NOT _compile_rc EQUAL 0)
    message(FATAL_ERROR
      "Expected generated output for '${SMOKE_SOURCE}' to compile successfully.\n"
      "Generated file: ${_output}\n"
      "Compiler output:\n${_compile_out}\n${_compile_err}")
  endif()
endif()
