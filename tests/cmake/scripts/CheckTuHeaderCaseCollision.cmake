# Reject case-insensitive collisions between generated TU headers.
include("${CMAKE_CURRENT_LIST_DIR}/TuCollisionFixture.cmake")

if(NOT DEFINED REQUIRED_SUBSTRING)
  set(REQUIRED_SUBSTRING "multiple sources map to the same TU output header")
endif()
gentest_prepare_tu_collision_fixture(_codegen_cmd _work_dir tu_header_case_collision
  a/lower_case.cpp b/Lower_Case.cpp BUILD_OBJECTS)

execute_process(
  COMMAND ${_codegen_cmd}
  RESULT_VARIABLE _build_rc
  OUTPUT_VARIABLE _build_out
  ERROR_VARIABLE _build_err
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_STRIP_TRAILING_WHITESPACE
  WORKING_DIRECTORY "${_work_dir}"
)

set(_all "${_build_out}\n${_build_err}")
if(_build_rc EQUAL 0)
  message(FATAL_ERROR "Expected build to fail due to TU header case-collision, but exit code was 0. Output:\n${_all}")
endif()

string(FIND "${_all}" "${REQUIRED_SUBSTRING}" _pos)
if(_pos EQUAL -1)
  message(FATAL_ERROR "Expected substring not found in build output: '${REQUIRED_SUBSTRING}'. Output:\n${_all}")
endif()

message(STATUS "TU header case-collision check passed (build failed with expected message)")
