include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")

gentest_find_supported_ninja(_ninja _reason)
if(NOT _ninja)
  message(FATAL_ERROR "Multi-config compilation database regression requires Ninja: ${_reason}")
endif()

# Only build the codegen targets. The two directories share a database, and
# the configuration name in the build path must not affect command selection.
set(ENV{CMAKE_CONFIGURATION_TYPES} "Debug;Release")
set(_src "${BUILD_ROOT}/src")
set(_build "${BUILD_ROOT}/Debug/build")
gentest_remove_fixture_path("${_src}")
gentest_remove_fixture_path("${_build}")
file(MAKE_DIRECTORY "${_src}")
file(WRITE "${_src}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.31)
project(shared_compdb LANGUAGES CXX)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
include("${GENTEST_SOURCE_DIR}/cmake/GentestCodegen.cmake")
add_custom_target(generate_both)
add_subdirectory(first)
add_subdirectory(second)
]=])
foreach(_name IN ITEMS first second)
  file(MAKE_DIRECTORY "${_src}/${_name}")
  file(WRITE "${_src}/${_name}/CMakeLists.txt" [=[
get_filename_component(name "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
if(name STREQUAL "second")
  add_library(${name} STATIC cases.inl)
  set_source_files_properties(cases.inl PROPERTIES LANGUAGE CXX COMPILE_DEFINITIONS "SOURCE_MODE=$<IF:$<CONFIG:Debug>,1,${RELEASE_MODE}>")
else()
  add_library(${name} STATIC cases.cpp)
endif()
if(WITH_EXTRA AND name STREQUAL "first")
  target_sources(${name} PRIVATE extra.cpp)
endif()
target_compile_features(${name} PRIVATE cxx_std_20)
target_compile_definitions(${name} PRIVATE "MODE=$<IF:$<CONFIG:Debug>,1,${RELEASE_MODE}>")
gentest_attach_codegen(${name} OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
get_target_property(generate ${name} GENTEST_CODEGEN_DEP_TARGET)
add_dependencies(generate_both ${generate})
]=])
  file(WRITE "${_src}/${_name}/cases.cpp" "#include \"cases.hpp\"\nvoid check_mode() {}\n")
  file(WRITE "${_src}/${_name}/cases.inl" [=[
#if !defined(SOURCE_MODE) || SOURCE_MODE != MODE
#error Missing configuration-specific source definition
#endif
#include "cases.hpp"
void check_mode() {}
]=])
  file(WRITE "${_src}/${_name}/cases.hpp" [=[
#if MODE == 1
[[using gentest: test("mode/1")]] void check_mode();
#elif MODE == 2
[[using gentest: test("mode/2")]] void check_mode();
#elif MODE == 3
[[using gentest: test("mode/3")]] void check_mode();
#else
#error Missing MODE definition
#endif
]=])
endforeach()
file(WRITE "${_src}/first/extra.cpp" "void extra() {}\n")

# On Windows the codegen arguments are in a response file.
set(_codegen_command "--require-benchmark-api-version=1|[.]codegen[.][^ ]*[.]rsp")
set(_generator "Ninja Multi-Config")
function(_configure release_mode with_extra)
  gentest_check_run_or_fail(
    COMMAND "${CMAKE_COMMAND}" -G "${_generator}" -S "${_src}" -B "${_build}"
      ${_strategy}
      "-DCMAKE_MAKE_PROGRAM=${_ninja}" "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}"
      "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}" "-DGENTEST_SOURCE_DIR=${GENTEST_SOURCE_DIR}"
      "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}" "-DGENTEST_CODEGEN_HOST_CLANG=${GENTEST_CODEGEN_HOST_CLANG}"
      "-DRELEASE_MODE=${release_mode}" "-DWITH_EXTRA=${with_extra}")
endfunction()

function(_check config mode filters generations expected_entries)
  gentest_check_run_or_fail(
    COMMAND "${_ninja}" -f "build-${config}.ninja" -j2 -v generate_both
    WORKING_DIRECTORY "${_build}" OUTPUT_VARIABLE _out)

  # Count actual invocations: the generator preserves timestamps on a rerun.
  string(REGEX MATCHALL "--filter-compdb=${config}" _filters "${_out}")
  string(REGEX MATCHALL "${_codegen_command}" _generations "${_out}")
  list(LENGTH _filters _filter_count)
  list(LENGTH _generations _generation_count)
  if(NOT _filter_count EQUAL filters OR NOT _generation_count EQUAL generations)
    message(FATAL_ERROR "${config}: expected ${filters} filter and ${generations} codegen invocations.\n${_out}")
  endif()

  file(READ "${_build}/CMakeFiles/gentest/compdb/${config}/compile_commands.json" _db)
  string(JSON _count LENGTH "${_db}")
  if(NOT _count EQUAL expected_entries)
    message(FATAL_ERROR "${config}: expected ${expected_entries} compile commands.\n${_db}")
  endif()
  math(EXPR _last "${_count} - 1")
  foreach(_idx RANGE ${_last})
    string(JSON _command GET "${_db}" ${_idx} command)
    if(NOT _command MATCHES "MODE=${mode}([ \"]|$)")
      message(FATAL_ERROR "${config}: expected MODE=${mode} in ${_command}")
    endif()
  endforeach()
  foreach(_name IN ITEMS first second)
    file(READ "${_build}/${_name}/generated/${config}/tu_0000_cases.header_registration.gentest.cpp" _text)
    if(NOT _text MATCHES "mode/${mode}")
      message(FATAL_ERROR "${config}: missing mode/${mode} in ${_name} registration.\n${_text}")
    endif()
  endforeach()
endfunction()

_configure(2 ON)
_check(Debug 1 1 2 6)
_check(Release 2 1 2 6)
_check(Debug 1 0 0 6)

# Reconfigure with unchanged content, then change only Release.
_configure(2 ON)
file(TOUCH_NOCREATE "${_build}/compile_commands.json")
_check(Debug 1 1 0 6)
_configure(3 ON)
_check(Debug 1 1 0 6)
_check(Release 3 1 2 6)

# Removing an authored source must also remove its registration command.
_configure(3 OFF)
_check(Debug 1 1 2 4)
_check(Release 3 1 2 4)
_check(Release 3 0 0 4)

if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.2)
  set(_build "${BUILD_ROOT}/Debug/short")
  gentest_remove_fixture_path("${_build}")
  set(_strategy "-DCMAKE_INTERMEDIATE_DIR_STRATEGY=SHORT")
  _configure(2 ON)
  _check(Debug 1 1 2 6)
  _check(Release 2 1 2 6)
endif()

# Preserve complete records, including Windows paths and argument arrays.
set(_input "${_src}/compile_commands.json")
set(_output "${_build}/probe/compile_commands.json")
set(_filter "${PROG}" --filter-compdb=Debug --compdb "${_src}" --output-dir "${_build}/probe")
set(_expected [=[{"output":"C:\\obj\\Debug\\a.obj","file":"a.cpp","arguments":["cl","/DNAME=a;b","a.cpp"]}]=])
file(WRITE "${_input}" "[{},${_expected},{\"output\":\"obj/DebugExtra/a.o\"}]")
gentest_check_run_or_fail(COMMAND ${_filter})
file(READ "${_output}" _filtered)
string(JSON _equal EQUAL "${_filtered}" "[${_expected}]")
if(NOT _equal)
  message(FATAL_ERROR "Unexpected filtered records: ${_filtered}")
endif()

# A failed update must leave the last usable database intact.
function(_reject content reason)
  file(WRITE "${_input}" "${content}")
  execute_process(COMMAND ${_filter} RESULT_VARIABLE _rc ERROR_VARIABLE _err)
  file(READ "${_output}" _actual)
  if(NOT _rc EQUAL 1 OR NOT _err MATCHES "${reason}" OR NOT _actual STREQUAL _filtered)
    message(FATAL_ERROR "Expected '${reason}' and unchanged output. Got ${_rc}: ${_err}\n${_actual}")
  endif()
endfunction()
_reject("[" "failed to parse")
_reject("{}" "expected an array")
_reject("[]" "no compile commands for configuration 'Debug'")

# Single-config siblings must also share one producer across reconfigures.
set(_generator Ninja)
set(_strategy "-DCMAKE_BUILD_TYPE=Release")
set(_build "${BUILD_ROOT}/single")
gentest_remove_fixture_path("${_build}")
set(_shared "${_build}/CMakeFiles/gentest/compdb/compile_commands.json")
function(_check_single copies generations mode)
  gentest_check_run_or_fail(COMMAND "${_ninja}" -j2 -v generate_both WORKING_DIRECTORY "${_build}" OUTPUT_VARIABLE _out)
  string(REGEX MATCHALL "copy_if_different [^
]*compile_commands.json" _copies "${_out}")
  string(REGEX MATCHALL "${_codegen_command}" _generations "${_out}")
  list(LENGTH _copies _copy_count)
  list(LENGTH _generations _generation_count)
  if(NOT _copy_count EQUAL copies OR NOT _generation_count EQUAL generations OR NOT EXISTS "${_shared}")
    message(FATAL_ERROR "Expected ${copies} shared copies and ${generations} generations: ${_out}")
  endif()
  foreach(_name IN ITEMS first second)
    file(READ "${_build}/${_name}/generated/tu_0000_cases.header_registration.gentest.cpp" _text)
    if(NOT _text MATCHES "mode/${mode}")
      message(FATAL_ERROR "Expected mode/${mode} in ${_name}: ${_text}")
    endif()
  endforeach()
endfunction()
_configure(2 OFF)
_check_single(1 2 2)
_check_single(0 0 2)
file(TOUCH_NOCREATE "${_build}/compile_commands.json")
_check_single(1 0 2)
_configure(3 OFF)
_check_single(1 2 3)
file(REMOVE "${_shared}")
_check_single(1 2 3)
