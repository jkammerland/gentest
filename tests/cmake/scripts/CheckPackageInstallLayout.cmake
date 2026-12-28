# Relocate a runtime-only package with custom data and include directories.
#
# Requires:
#  -DBUILD_ROOT=<path to parent build dir>
#  -DGENTEST_SOURCE_DIR=<path to gentest source tree>
#  -DGENERATOR=<cmake generator name>
# Optional:
#  -DGENERATOR_PLATFORM=<platform>
#  -DGENERATOR_TOOLSET=<toolset>
#  -DTOOLCHAIN_FILE=<toolchain.cmake>
#  -DMAKE_PROGRAM=<path>
#  -DC_COMPILER=<path>
#  -DCXX_COMPILER=<path>
#  -DBUILD_TYPE=<Debug|Release|...>
#  -DBUILD_CONFIG=<Debug|Release|...>   (multi-config generators)

if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckPackageInstallLayout.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckPackageInstallLayout.cmake: GENTEST_SOURCE_DIR not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")

set(_work_dir "${BUILD_ROOT}/package_install_layout")
set(_producer_build_dir "${_work_dir}/p")
set(_install_prefix "${_work_dir}/prefix")
set(_consumer_source_dir "${_work_dir}/consumer")
set(_consumer_build_dir "${_work_dir}/c")
# Deliberately not one directory deep, unlike the default "share".
set(_datadir "data/gentest-layout")
set(_includedir "sdk/headers")
gentest_remove_fixture_path("${_work_dir}")
file(MAKE_DIRECTORY "${_consumer_source_dir}")

set(_cmake_gen_args -G "${GENERATOR}")
if(DEFINED GENERATOR_PLATFORM AND NOT "${GENERATOR_PLATFORM}" STREQUAL "")
  list(APPEND _cmake_gen_args -A "${GENERATOR_PLATFORM}")
endif()
if(DEFINED GENERATOR_TOOLSET AND NOT "${GENERATOR_TOOLSET}" STREQUAL "")
  list(APPEND _cmake_gen_args -T "${GENERATOR_TOOLSET}")
endif()

set(_cmake_cache_args)
if(DEFINED C_COMPILER AND NOT "${C_COMPILER}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_C_COMPILER=${C_COMPILER}")
endif()
if(DEFINED CXX_COMPILER AND NOT "${CXX_COMPILER}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}")
endif()
if(DEFINED MAKE_PROGRAM AND NOT "${MAKE_PROGRAM}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()
if(DEFINED TOOLCHAIN_FILE AND NOT "${TOOLCHAIN_FILE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()
if(DEFINED BUILD_TYPE AND NOT "${BUILD_TYPE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}")
endif()
if(DEFINED CXX_COMPILER AND NOT "${CXX_COMPILER}" STREQUAL "")
  gentest_append_windows_native_llvm_cache_args(_cmake_cache_args "${CXX_COMPILER}" ${_cmake_cache_args})
endif()

message(STATUS "Configure a runtime-only producer with CMAKE_INSTALL_DATADIR=${_datadir}...")
gentest_check_run_or_fail(
  COMMAND
    "${CMAKE_COMMAND}"
    ${_cmake_gen_args}
    -S "${GENTEST_SOURCE_DIR}"
    -B "${_producer_build_dir}"
    ${_cmake_cache_args}
    "-Dgentest_INSTALL=ON"
    "-Dgentest_BUILD_TESTING=OFF"
    "-DGENTEST_BUILD_CODEGEN=OFF"
    "-DGENTEST_ENABLE_PUBLIC_MODULES=OFF"
    "-DCMAKE_INSTALL_DATADIR=${_datadir}"
    "-DCMAKE_INSTALL_INCLUDEDIR=${_includedir}"
    "-DCMAKE_INSTALL_PREFIX=${_install_prefix}"
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

set(_producer_build_args --build "${_producer_build_dir}" --target install)
if(DEFINED BUILD_CONFIG AND NOT "${BUILD_CONFIG}" STREQUAL "")
  list(APPEND _producer_build_args --config "${BUILD_CONFIG}")
endif()
message(STATUS "Build and install the producer into '${_install_prefix}'...")
gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" ${_producer_build_args}
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

# The consumer must only see the relocated prefix through the exported targets.
set(_original_prefix "${_install_prefix}")
set(_install_prefix "${_work_dir}/relocated")
file(RENAME "${_original_prefix}" "${_install_prefix}")
if(NOT EXISTS "${_install_prefix}/${_includedir}/gentest/runner.h")
  message(FATAL_ERROR "Missing runner.h under CMAKE_INSTALL_INCLUDEDIR=${_includedir}")
endif()

set(_config_dir "${_install_prefix}/${_datadir}/cmake/gentest")
foreach(_installed IN ITEMS
    "${_config_dir}/gentestConfig.cmake"
    "${_config_dir}/GentestCodegen.cmake"
    "${_config_dir}/gentest/CodegenToolchain.cmake"
    "${_config_dir}/gentest/TuMode.cmake"
    "${_config_dir}/gentest/registration.cppm")
  if(NOT EXISTS "${_installed}")
    message(FATAL_ERROR
      "Expected '${_installed}' under CMAKE_INSTALL_DATADIR.")
  endif()
endforeach()
if(EXISTS "${_config_dir}/gentestHarnessTargets.cmake"
   AND NOT EXISTS "${_install_prefix}/libexec/gentest/gentest_harness_supervisor")
  message(FATAL_ERROR "The package describes the network harness but doesn't contain its supervisor.")
endif()
if(EXISTS "${_install_prefix}/share/cmake/gentest")
  message(FATAL_ERROR
    "CMake helpers were installed under the hard-coded '${_install_prefix}/share/cmake/gentest' although "
    "CMAKE_INSTALL_DATADIR is '${_datadir}'.")
endif()

set(_producer_fmt_dir "")
file(STRINGS "${_producer_build_dir}/CMakeCache.txt" _producer_fmt_dir_line REGEX "^fmt_DIR:PATH=" LIMIT_COUNT 1)
if(_producer_fmt_dir_line)
  string(REGEX REPLACE "^fmt_DIR:PATH=" "" _producer_fmt_dir "${_producer_fmt_dir_line}")
endif()

# The producer is runtime-only, so stand in for its tool: the lookup only needs
# an existing file. A second prefix holds a decoy that must never be selected.
if(CMAKE_HOST_WIN32)
  set(_exe_ext ".exe")
else()
  set(_exe_ext "")
endif()
set(_installed_tool "${_install_prefix}/bin/gentest_codegen${_exe_ext}")
set(_decoy_prefix "${_work_dir}/decoy")
set(_decoy_tool "${_decoy_prefix}/bin/gentest_codegen${_exe_ext}")
file(WRITE "${_installed_tool}" "stand-in for the installed tool\n")
file(WRITE "${_decoy_tool}" "decoy from another prefix\n")
file(TO_CMAKE_PATH "${GENTEST_SOURCE_DIR}" _gentest_source_dir)

file(CONFIGURE OUTPUT "${_consumer_source_dir}/CMakeLists.txt" CONTENT [=[
cmake_minimum_required(VERSION 3.31)
project(gentest_install_layout_consumer LANGUAGES CXX)
enable_testing()

find_package(gentest CONFIG REQUIRED)
if(NOT COMMAND gentest_attach_codegen)
  message(FATAL_ERROR "find_package(gentest) did not provide gentest_attach_codegen()")
endif()
if(NOT TARGET gentest::gentest_main)
  message(FATAL_ERROR "find_package(gentest) did not provide gentest::gentest_main")
endif()

# PACKAGE_PREFIX_DIR names the prefix of whichever package config is being
# loaded, e.g. when another package's config attaches codegen. It and the
# consumer's own install layout say nothing about where gentest is installed.
set(PACKAGE_PREFIX_DIR "@_decoy_prefix@")
set(CMAKE_INSTALL_BINDIR "not-the-producer-bindir")

add_executable(layout_cases cases.cpp)
target_link_libraries(layout_cases PRIVATE gentest::gentest_main)
gentest_attach_codegen(layout_cases OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
_gentest_find_installed_tool(resolved_tool gentest_codegen)
file(WRITE "${CMAKE_BINARY_DIR}/resolved_tool.txt" "${resolved_tool}")

# This executable supplies its own case table, so it also works in a package without codegen.
add_executable(supervised_cases "@_gentest_source_dir@/tests/death_supervisor/probe.cpp")
target_link_libraries(supervised_cases PRIVATE gentest::gentest_runtime)
gentest_discover_tests(supervised_cases TEST_FILTER "probe/death" DEATH_EXPECT_SUBSTRING "fatal diagnostic"
  DEATH_TIMEOUT_MS 30000 DEATH_INACTIVITY_MS 10000)
]=] @ONLY)
file(WRITE "${_consumer_source_dir}/cases.cpp" "int layout_cases_marker = 0;\n")

set(_consumer_cache_args ${_cmake_cache_args}
  "-DCMAKE_PREFIX_PATH=${_install_prefix}"
  "-Dgentest_DIR=${_config_dir}")
if(NOT "${_producer_fmt_dir}" STREQUAL "" AND IS_DIRECTORY "${_producer_fmt_dir}")
  list(APPEND _consumer_cache_args "-Dfmt_DIR=${_producer_fmt_dir}")
endif()

message(STATUS "Configure a find_package(gentest) consumer...")
gentest_check_run_or_fail(
  COMMAND
    "${CMAKE_COMMAND}"
    ${_cmake_gen_args}
    -S "${_consumer_source_dir}"
    -B "${_consumer_build_dir}"
    ${_consumer_cache_args}
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

file(READ "${_consumer_build_dir}/resolved_tool.txt" _resolved_tool)
cmake_path(SET _resolved_tool NORMALIZE "${_resolved_tool}")
cmake_path(SET _expected_tool NORMALIZE "${_installed_tool}")
if(NOT _resolved_tool STREQUAL _expected_tool)
  message(FATAL_ERROR
    "The installed helper must resolve gentest_codegen from its own installation, not from "
    "PACKAGE_PREFIX_DIR or a guessed prefix.\n"
    "Expected: '${_expected_tool}'\n"
    "Resolved: '${_resolved_tool}'")
endif()

set(_build_supervised --build "${_consumer_build_dir}" --target supervised_cases)
set(_run_supervised --test-dir "${_consumer_build_dir}" --output-on-failure --no-tests=error -R "^death/probe/death$")
if(BUILD_CONFIG)
  list(APPEND _build_supervised --config "${BUILD_CONFIG}")
  list(APPEND _run_supervised -C "${BUILD_CONFIG}")
endif()
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" ${_build_supervised} WORKING_DIRECTORY "${_work_dir}")
gentest_check_run_or_fail(COMMAND "${CMAKE_CTEST_COMMAND}" ${_run_supervised} WORKING_DIRECTORY "${_work_dir}")

file(RENAME "${_install_prefix}" "${_original_prefix}")
set(_install_prefix "${_original_prefix}")

# A source-tree helper has no installation and must not probe around the repository.
set(_source_probe "${_work_dir}/source_probe.cmake")
file(CONFIGURE OUTPUT "${_source_probe}" CONTENT [=[
set(CMAKE_CROSSCOMPILING FALSE)
set(PACKAGE_PREFIX_DIR "@_decoy_prefix@")
include("@_gentest_source_dir@/cmake/gentest/CodegenToolchain.cmake")
_gentest_find_installed_tool(resolved_tool gentest_codegen)
if(NOT "${resolved_tool}" STREQUAL "")
  message(FATAL_ERROR "The source-tree helper resolved an installed gentest_codegen: '${resolved_tool}'")
endif()
]=] @ONLY)
gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" -P "${_source_probe}"
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

# Reuse the built producer with fixed data and a prefix-relative binary directory.
set(_absolute_data "${_install_prefix}/absolute-data")
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" -S "${GENTEST_SOURCE_DIR}" -B "${_producer_build_dir}"
  "-DCMAKE_INSTALL_DATADIR=${_absolute_data}" WORKING_DIRECTORY "${_work_dir}")
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" ${_producer_build_args} WORKING_DIRECTORY "${_work_dir}")
set(_absolute_config "${_absolute_data}/cmake/gentest")
file(CONFIGURE OUTPUT "${_work_dir}/absolute.cmake" CONTENT [=[
cmake_minimum_required(VERSION 3.31)
set(PACKAGE_PREFIX_DIR "@_decoy_prefix@")
include("@_absolute_config@/gentest/CodegenToolchain.cmake")
foreach(tool IN ITEMS gentest_codegen gentest_supervise)
  _gentest_find_installed_tool(resolved "${tool}")
  if(NOT resolved STREQUAL "@_install_prefix@/bin/${tool}@_exe_ext@")
    message(FATAL_ERROR "Unexpected ${tool} path: '${resolved}'")
  endif()
endforeach()
]=] @ONLY)
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" -P "${_work_dir}/absolute.cmake"
  WORKING_DIRECTORY "${_work_dir}")

message(STATUS "Installed gentest package works with relative and absolute data directories")
