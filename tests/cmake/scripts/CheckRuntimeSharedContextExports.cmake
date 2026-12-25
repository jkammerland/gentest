# Requires:
#  -DSOURCE_DIR=<fixture source dir>
#  -DBUILD_ROOT=<path to parent build dir>
#  -DGENTEST_SOURCE_DIR=<path to gentest source tree>
# Optional:
#  -DGENERATOR=<cmake generator name>
#  -DGENERATOR_PLATFORM=<platform>
#  -DGENERATOR_TOOLSET=<toolset>
#  -DTOOLCHAIN_FILE=<toolchain.cmake>
#  -DMAKE_PROGRAM=<path>
#  -DC_COMPILER=<path>
#  -DCXX_COMPILER=<path>
#  -DBUILD_TYPE=<Debug|Release|...>
#  -DBUILD_CONFIG=<Debug|Release|...>
#  -DLLVM_DIR=<path>
#  -DClang_DIR=<path>

if(NOT DEFINED SOURCE_DIR OR "${SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckRuntimeSharedContextExports.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckRuntimeSharedContextExports.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckRuntimeSharedContextExports.cmake: GENTEST_SOURCE_DIR not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

set(_work_dir "${BUILD_ROOT}/runtime_shared_context_exports")
set(_src_dir "${_work_dir}/src")
set(_build_dir "${_work_dir}/build")
file(REMOVE_RECURSE "${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")
file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")

# Keep configure, build and generated target metadata on the same configuration.
set(_build_config "${BUILD_CONFIG}")
if("${_build_config}" STREQUAL "")
  set(_build_config "${BUILD_TYPE}")
endif()
if("${_build_config}" STREQUAL "")
  if(CMAKE_HOST_WIN32)
    set(_build_config RelWithDebInfo)
  else()
    set(_build_config Debug)
  endif()
endif()
gentest_resolve_fixture_build_type(_build_config "${CXX_COMPILER}" "${_build_config}")

set(_cmake_gen_args -G "${GENERATOR}")
if(DEFINED GENERATOR_PLATFORM AND NOT "${GENERATOR_PLATFORM}" STREQUAL "")
  list(APPEND _cmake_gen_args -A "${GENERATOR_PLATFORM}")
endif()
if(DEFINED GENERATOR_TOOLSET AND NOT "${GENERATOR_TOOLSET}" STREQUAL "")
  list(APPEND _cmake_gen_args -T "${GENERATOR_TOOLSET}")
endif()

set(_cmake_cache_args
  "-DGENTEST_SOURCE_DIR=${GENTEST_SOURCE_DIR}")
if(GENERATOR STREQUAL "Ninja" OR GENERATOR STREQUAL "Ninja Multi-Config")
  gentest_find_supported_ninja(_supported_ninja _supported_ninja_reason)
  if(NOT _supported_ninja)
    gentest_skip_test("runtime shared context export regression: ${_supported_ninja_reason}")
    return()
  endif()
  list(APPEND _cmake_cache_args "-DCMAKE_MAKE_PROGRAM=${_supported_ninja}")
elseif(DEFINED MAKE_PROGRAM AND NOT "${MAKE_PROGRAM}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()
if(DEFINED TOOLCHAIN_FILE AND NOT "${TOOLCHAIN_FILE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()
if(DEFINED C_COMPILER AND NOT "${C_COMPILER}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_C_COMPILER=${C_COMPILER}")
endif()
if(DEFINED CXX_COMPILER AND NOT "${CXX_COMPILER}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(DEFINED LLVM_DIR AND NOT "${LLVM_DIR}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DLLVM_DIR=${LLVM_DIR}")
endif()
if(DEFINED Clang_DIR AND NOT "${Clang_DIR}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DClang_DIR=${Clang_DIR}")
endif()
list(APPEND _cmake_cache_args "-DCMAKE_BUILD_TYPE=${_build_config}")
gentest_append_host_apple_sysroot(_cmake_cache_args)

message(STATUS "Configure runtime shared context export fixture...")
gentest_check_run_or_fail(
  COMMAND
    "${CMAKE_COMMAND}"
    ${_cmake_gen_args}
    -S "${_src_dir}"
    -B "${_build_dir}"
    ${_cmake_cache_args}
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

message(STATUS "Build runtime shared context export fixture...")
gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" --build "${_build_dir}" --config "${_build_config}"
    --target runtime_shared_context_consumer runtime_shared_fixture_consumer
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

file(READ "${_build_dir}/gentest-fixture-targets/runtime_shared_context_consumer/program_${_build_config}.txt" _prog)
set(_run_command "${_prog}")
if(CMAKE_HOST_WIN32)
  get_filename_component(_prog_dir "${_prog}" DIRECTORY)
  file(GLOB_RECURSE _runtime_dlls
    LIST_DIRECTORIES FALSE
    "${_build_dir}/*gentest*.dll")
  foreach(_runtime_dll IN LISTS _runtime_dlls)
    get_filename_component(_runtime_name "${_runtime_dll}" NAME)
    file(COPY_FILE "${_runtime_dll}" "${_prog_dir}/${_runtime_name}" ONLY_IF_DIFFERENT)
  endforeach()
endif()
gentest_check_run_or_fail(
  COMMAND ${_run_command}
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

# Both executables have the same output directory, so the DLLs are in place.
file(READ "${_build_dir}/gentest-fixture-targets/runtime_shared_fixture_consumer/program_${_build_config}.txt" _fixture_prog)
# A conflicting registration lasts for the whole process, so each scenario has its own.
foreach(_scenario IN ITEMS shared private layout)
  message(STATUS "Run the shared fixture scenario '${_scenario}'...")
  gentest_check_run_or_fail(
    COMMAND "${_fixture_prog}" ${_scenario}
    WORKING_DIRECTORY "${_work_dir}"
    STRIP_TRAILING_WHITESPACE)
endforeach()

message(STATUS "Observed shared runtime context consumer success")
