# Check what gentest_attach_codegen() reads from its target, and when. Building
# only the codegen targets makes a missing dependency fail on every run.
foreach(_required IN ITEMS SOURCE_DIR BUILD_ROOT GENTEST_SOURCE_DIR PROG CXX_COMPILER)
  if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
    message(FATAL_ERROR "CheckCodegenTargetInputs.cmake: ${_required} not set")
  endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")

gentest_find_supported_ninja(_ninja _ninja_reason)
if(NOT _ninja)
  message(FATAL_ERROR "Codegen target input check requires Ninja: ${_ninja_reason}")
endif()

set(_work_dir "${BUILD_ROOT}/codegen_target_inputs")
gentest_remove_fixture_path("${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")
set(_build_dir "${_work_dir}/build")

set(_cache_args
  "-DGENTEST_SOURCE_DIR=${GENTEST_SOURCE_DIR}"
  "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}"
  "-DCMAKE_MAKE_PROGRAM=${_ninja}"
  "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}"
  "-DCMAKE_BUILD_TYPE=RelWithDebInfo")
if(DEFINED TOOLCHAIN_FILE AND NOT "${TOOLCHAIN_FILE}" STREQUAL "")
  list(APPEND _cache_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()
if(DEFINED GENTEST_CODEGEN_HOST_CLANG AND NOT "${GENTEST_CODEGEN_HOST_CLANG}" STREQUAL "")
  list(APPEND _cache_args "-DGENTEST_CODEGEN_HOST_CLANG=${GENTEST_CODEGEN_HOST_CLANG}")
endif()

set(_failures "")
function(_gentest_expect_text label text)
  cmake_parse_arguments(PARSE_ARGV 2 EXPECT "" "" "PRESENT;ABSENT")
  foreach(_kind IN ITEMS PRESENT ABSENT)
    foreach(_needle IN LISTS EXPECT_${_kind})
      string(FIND "${text}" "${_needle}" _pos)
      if((_kind STREQUAL "PRESENT" AND _pos EQUAL -1) OR (_kind STREQUAL "ABSENT" AND NOT _pos EQUAL -1))
        string(APPEND _failures "${label}: expected '${_needle}' to be ${_kind}\n")
      endif()
    endforeach()
  endforeach()
  set(_failures "${_failures}" PARENT_SCOPE)
endfunction()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${SOURCE_DIR}" -B "${_build_dir}" ${_cache_args}
  RESULT_VARIABLE _configure_rc
  OUTPUT_VARIABLE _configure_out
  ERROR_VARIABLE _configure_err)
if(NOT _configure_rc EQUAL 0)
  message(FATAL_ERROR "Configure failed.\n${_configure_out}\n${_configure_err}")
endif()

# CMake wraps warning text, so compare it with single spaces.
string(REGEX REPLACE "[ \t\r\n]+" " " _warnings "${_configure_err}")
_gentest_expect_text("configure warnings" "${_warnings}"
  PRESENT
    "gentest_attach_codegen(late_tests): these files were added"
    "${SOURCE_DIR}/late/late.cpp"
    "${SOURCE_DIR}/late/late.hpp"
    "${SOURCE_DIR}/late/late_set.hpp"
    "gentest_attach_codegen(archived_tests): the linker drops tests"
    "gentest_attach_codegen(cyclic_helper): ignoring unknown arguments: STRICT_FIXTURES"
    "gentest_discover_tests(late_tests): ignoring unknown arguments: FAIL_IF_EMPTY"
    "gentest_add_mocks(my--mocks): ignoring unknown arguments: HEADERS"
  ABSENT
    "gentest_attach_codegen(narrowed_tests)"
    "gentest_attach_codegen(cyclic):"
    "gentest_attach_codegen(cyclic_helper): the linker"
    "gentest_attach_codegen(my--mocks)"
    "gentest_attach_codegen(ordered)"
    "gentest_attach_codegen(unit_tests)"
    "moc_late.cpp"
    "notes.txt")

include("${_build_dir}/paths.cmake")
foreach(_source IN LISTS MOCK_SOURCES)
  if(_source MATCHES "_anchor[.]cpp$")
    file(READ "${_source}" _anchor_text)
  endif()
endforeach()
_gentest_expect_text("mock anchor" "${_anchor_text}" PRESENT "int explicit_mock_anchor_" ABSENT "__")

foreach(_name IN ITEMS ORDERED UNIT)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${_build_dir}" --target "${${_name}_CODEGEN}"
    RESULT_VARIABLE _build_rc
    OUTPUT_VARIABLE _build_out
    ERROR_VARIABLE _build_out)
  set(_registrations "")
  if(NOT _build_rc EQUAL 0)
    string(APPEND _failures "${${_name}_CODEGEN}: clean build failed\n${_build_out}\n")
  else()
    foreach(_output IN LISTS ${_name}_OUTPUTS)
      if(_output MATCHES "[.]header_registration[.]gentest[.]cpp$")
        file(READ "${_output}" _text)
        string(APPEND _registrations "${_text}")
      endif()
    endforeach()
  endif()
  set(_${_name}_registrations "${_registrations}")
endforeach()
_gentest_expect_text("ordered registration" "${_ORDERED_registrations}" PRESENT "ordered/case")
_gentest_expect_text("unit registration" "${_UNIT_registrations}" PRESENT "unit/case" "unit/extra" ABSENT "parent/case")

# The registration source declares the cases again, so it needs the definition too.
file(READ "${_build_dir}/compile_commands.json" _compdb)
string(JSON _command_count LENGTH "${_compdb}")
math(EXPR _last_command "${_command_count} - 1")
set(_unit_commands "")
foreach(_index RANGE ${_last_command})
  string(JSON _file GET "${_compdb}" ${_index} file)
  if(_file MATCHES "unit_tests.*suite[.]header_registration[.]gentest[.]cpp$")
    string(JSON _command GET "${_compdb}" ${_index} command)
    string(APPEND _unit_commands "${_command}\n")
  endif()
endforeach()
_gentest_expect_text("unit registration command" "${_unit_commands}" PRESENT "UNIT_EXTRA=1")

if(_failures)
  message(FATAL_ERROR "${_failures}")
endif()
