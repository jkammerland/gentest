include("${CMAKE_CURRENT_LIST_DIR}/PackageFixtureContext.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")

if(NOT DEFINED PACKAGE_PRODUCER_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "PACKAGE_PRODUCER_ROOT and BUILD_ROOT are required")
endif()
gentest_package_fixture_context()
if(NOT IS_DIRECTORY "${_install_prefix}")
  message(FATAL_ERROR "The installed process supervision test requires the Gentest package fixture")
endif()

# Give the consumer its own source and prefix while other tests use the shared install.
set(_source "${BUILD_ROOT}/src")
set(_build "${BUILD_ROOT}/b")
set(_prefix "${BUILD_ROOT}/relocated sdk")
file(REMOVE_RECURSE "${BUILD_ROOT}")
file(COPY "${SOURCE_DIR}/" DESTINATION "${_source}")
file(COPY "${_install_prefix}/" DESTINATION "${_prefix}")

gentest_read_cache_value("${_producer_build_dir}/CMakeCache.txt" fmt_DIR _fmt_found _fmt_dir)
if(_fmt_found AND IS_DIRECTORY "${_fmt_dir}")
  list(APPEND _cmake_cache_args "-Dfmt_DIR=${_fmt_dir}")
endif()

gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" -S "${_source}" -B "${_build}"
    ${_cmake_generator_args} ${_cmake_cache_args}
    "-DCMAKE_PREFIX_PATH=${_prefix}" "-DPython3_EXECUTABLE=${Python3_EXECUTABLE}")

# Both package metadata and the executable must come from the relocated copy.
file(REAL_PATH "${_prefix}" _real_prefix)
foreach(_entry IN ITEMS gentest_DIR _supervisor)
  gentest_read_cache_value("${_build}/CMakeCache.txt" ${_entry} _found _path)
  if(NOT _found OR NOT EXISTS "${_path}")
    message(FATAL_ERROR "The process supervision consumer did not resolve ${_entry}")
  endif()
  file(REAL_PATH "${_path}" _real_path)
  cmake_path(IS_PREFIX _real_prefix "${_real_path}" NORMALIZE _inside_prefix)
  if(NOT _inside_prefix)
    message(FATAL_ERROR "${_entry} resolved outside the relocated Gentest prefix: '${_path}'")
  endif()
endforeach()

gentest_read_cache_value("${_build}/CMakeCache.txt" _supervisor _found _supervisor)
set(_build_args --build "${_build}")
if(NOT "${_effective_build_config}" STREQUAL "")
  list(APPEND _build_args --config "${_effective_build_config}")
endif()
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" ${_build_args})

set(_config_args)
if(NOT "${_effective_build_type}" STREQUAL "")
  list(APPEND _config_args -C "${_effective_build_type}")
endif()
gentest_check_run_or_fail(COMMAND "${Python3_EXECUTABLE}" "${_source}/check_fixture.py"
    "${_supervisor}" "${CMAKE_CTEST_COMMAND}" ${_config_args}
    WORKING_DIRECTORY "${_build}")
