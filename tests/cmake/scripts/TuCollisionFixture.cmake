include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")

function(gentest_prepare_tu_collision_fixture out_command out_work_dir scenario first_source second_source)
  cmake_parse_arguments(PARSE_ARGV 5 ARG "BUILD_OBJECTS" "" "")
  foreach(_required IN ITEMS SOURCE_DIR BUILD_ROOT GENERATOR PROG)
    if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
      message(FATAL_ERROR "gentest_${scenario} fixture requires ${_required}")
    endif()
  endforeach()

  set(_work_dir "${BUILD_ROOT}/${scenario}")
  set(_build_dir "${_work_dir}/build")
  set(_generated_dir "${_work_dir}/generated")
  file(REMOVE_RECURSE "${_work_dir}")
  file(MAKE_DIRECTORY "${_generated_dir}")

  # Configure the same object target for each source pair. The fixture exports
  # only this target's compile commands.
  set(_configure_args -G "${GENERATOR}"
    -S "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../tu_collision" -B "${_build_dir}"
    "-DFIRST_SOURCE=${SOURCE_DIR}/${first_source}"
    "-DSECOND_SOURCE=${SOURCE_DIR}/${second_source}")
  if(DEFINED GENERATOR_PLATFORM AND NOT "${GENERATOR_PLATFORM}" STREQUAL "")
    list(APPEND _configure_args -A "${GENERATOR_PLATFORM}")
  endif()
  if(DEFINED GENERATOR_TOOLSET AND NOT "${GENERATOR_TOOLSET}" STREQUAL "")
    list(APPEND _configure_args -T "${GENERATOR_TOOLSET}")
  endif()
  foreach(_key IN ITEMS TOOLCHAIN_FILE MAKE_PROGRAM C_COMPILER CXX_COMPILER BUILD_TYPE)
    if(DEFINED ${_key} AND NOT "${${_key}}" STREQUAL "")
      list(APPEND _configure_args "-DCMAKE_${_key}=${${_key}}")
    endif()
  endforeach()

  message(STATUS "Configure gentest_${scenario} fixture...")
  gentest_check_run_or_fail(
    COMMAND "${CMAKE_COMMAND}" ${_configure_args}
    STRIP_TRAILING_WHITESPACE
    WORKING_DIRECTORY "${_work_dir}")

  if(ARG_BUILD_OBJECTS)
    set(_build_args --build "${_build_dir}" --target tu_collision_objects)
    if(DEFINED BUILD_TYPE AND NOT "${BUILD_TYPE}" STREQUAL "")
      list(APPEND _build_args --config "${BUILD_TYPE}")
    endif()
    message(STATUS "Build gentest_${scenario} fixture target...")
    gentest_check_run_or_fail(
      COMMAND "${CMAKE_COMMAND}" ${_build_args}
      STRIP_TRAILING_WHITESPACE
      WORKING_DIRECTORY "${_work_dir}")
  endif()

  # Use the paths from the compilation database in the supplied source order.
  set(_compdb "${_build_dir}/compile_commands.json")
  file(READ "${_compdb}" _compdb_json)
  string(JSON _entries LENGTH "${_compdb_json}")
  if(NOT _entries EQUAL 2)
    message(FATAL_ERROR "Expected fixture compile_commands.json to have 2 entries, got ${_entries}")
  endif()
  set(_names "")
  set(_paths "")
  foreach(_idx RANGE 0 1)
    string(JSON _path GET "${_compdb_json}" ${_idx} file)
    get_filename_component(_name "${_path}" NAME)
    list(APPEND _names "${_name}")
    list(APPEND _paths "${_path}")
  endforeach()
  set(_sources "")
  foreach(_source IN ITEMS "${first_source}" "${second_source}")
    get_filename_component(_name "${_source}" NAME)
    list(FIND _names "${_name}" _index)
    if(_index EQUAL -1)
      message(FATAL_ERROR "Failed to locate ${_name} in '${_compdb}'")
    endif()
    list(GET _paths ${_index} _path)
    list(APPEND _sources "${_path}")
  endforeach()

  set(_command
    "${PROG}"
    --mock-registry "${_work_dir}/mock_registry.hpp"
    --mock-impl "${_work_dir}/mock_impl.hpp"
    --mock-domain-registry-output "${_work_dir}/mock_registry__domain_0000_header.hpp"
    --mock-domain-impl-output "${_work_dir}/mock_impl__domain_0000_header.hpp"
    --tu-out-dir "${_generated_dir}"
    --compdb "${_build_dir}"
    --source-root "${_build_dir}"
    ${_sources})
  if(DEFINED TARGET_ARG AND NOT "${TARGET_ARG}" STREQUAL "")
    list(APPEND _command -- "${TARGET_ARG}")
  endif()

  set(${out_command} "${_command}" PARENT_SCOPE)
  set(${out_work_dir} "${_work_dir}" PARENT_SCOPE)
endfunction()
