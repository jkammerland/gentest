# Distinct source names sharing a TU index fragment need distinct register symbols.
include("${CMAKE_CURRENT_LIST_DIR}/TuCollisionFixture.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

if(GENERATOR STREQUAL "Ninja" OR GENERATOR STREQUAL "Ninja Multi-Config")
  gentest_find_supported_ninja(_supported_ninja _supported_ninja_reason)
  if(NOT _supported_ninja)
    gentest_skip_test("gentest_tu_register_symbol_collision fixture: ${_supported_ninja_reason}")
    return()
  endif()
  set(MAKE_PROGRAM "${_supported_ninja}")
endif()

gentest_prepare_tu_collision_fixture(_codegen_cmd _work_dir tu_register_symbol_collision
  a/alpha_tu_0042_case.cpp b/beta_tu_0042_case.cpp)

gentest_check_run_or_fail(
  COMMAND
    ${_codegen_cmd}
  STRIP_TRAILING_WHITESPACE
  WORKING_DIRECTORY "${_work_dir}"
)

set(_headers
  "${_work_dir}/generated/alpha_tu_0042_case.h"
  "${_work_dir}/generated/beta_tu_0042_case.h")

set(_symbols)
foreach(_header IN LISTS _headers)
  if(NOT EXISTS "${_header}")
    message(FATAL_ERROR "Expected generated header '${_header}' not found")
  endif()
  file(READ "${_header}" _content)
  string(REGEX MATCH "register_tu_[0-9]+" _symbol "${_content}")
  if(_symbol STREQUAL "")
    message(FATAL_ERROR "No register_tu_* symbol found in '${_header}'")
  endif()
  list(APPEND _symbols "${_symbol}")
endforeach()

list(LENGTH _symbols _symbol_count)
set(_unique_symbols ${_symbols})
list(REMOVE_DUPLICATES _unique_symbols)
list(LENGTH _unique_symbols _unique_count)
if(NOT _symbol_count EQUAL _unique_count)
  message(FATAL_ERROR
    "register symbol collision detected for TU outputs. Symbols: ${_symbols}")
endif()

message(STATUS "TU register symbol collision check passed")
