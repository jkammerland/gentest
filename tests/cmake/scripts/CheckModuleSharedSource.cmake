foreach(_required IN ITEMS SOURCE_DIR BUILD_ROOT GENTEST_SOURCE_DIR PROG PROBE_GENERATOR)
  if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
    message(FATAL_ERROR "CheckModuleSharedSource.cmake: ${_required} not set")
  endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/FixturePrefixContext.cmake")

gentest_resolve_clang_fixture_compilers(_clang _clangxx)
gentest_find_supported_ninja(_ninja _ninja_reason)
if(NOT _clangxx OR NOT _ninja)
  gentest_skip_test("shared module source requires Clang and Ninja: ${_ninja_reason}")
  return()
endif()

gentest_resolve_fixture_build_type(_config "${_clangxx}" "${BUILD_TYPE}")
if(NOT _config)
  set(_config Debug)
endif()

set(_args -G "${PROBE_GENERATOR}" "-DCMAKE_BUILD_TYPE=${_config}"
  "-DCMAKE_MAKE_PROGRAM=${_ninja}" "-DCMAKE_CXX_COMPILER=${_clangxx}" "-DGENTEST_SOURCE_DIR=${GENTEST_SOURCE_DIR}")
if(TOOLCHAIN_FILE)
  list(APPEND _args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()

# Also cover the layout without CMakeFiles/<target>.dir.
if(PROBE_GENERATOR STREQUAL "Ninja Multi-Config" AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.2)
  list(APPEND _args "-DCMAKE_INTERMEDIATE_DIR_STRATEGY=SHORT")
endif()

gentest_find_clang_scan_deps(_scanner "${_clangxx}")
if(_scanner)
  list(APPEND _args "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_scanner}")
endif()
gentest_append_windows_native_llvm_cache_args(_args "${_clangxx}" ${_args})
gentest_append_external_codegen_cache_args(_args "${PROG}")
gentest_fixture_prefix_cache_args(_prefix_args _args CONFIG "${_config}")

set(_build "${BUILD_ROOT}/shared")
file(REMOVE_RECURSE "${_build}")
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_DIR}" -B "${_build}" ${_args} ${_prefix_args})
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" --build "${_build}" --config "${_config}" --target plain checked)

set(_bin "${_build}")
if(PROBE_GENERATOR STREQUAL "Ninja Multi-Config")
  string(APPEND _bin "/${_config}")
endif()

function(check_cases target expected)
  gentest_check_run_or_fail(COMMAND "${_bin}/${target}" --list-tests OUTPUT_VARIABLE listing)
  string(STRIP "${listing}" listing)
  if(NOT listing STREQUAL expected)
    message(FATAL_ERROR "${target} expected cases:\n${expected}\nFound:\n${listing}")
  endif()
endfunction()

check_cases(plain "shared/common")
check_cases(checked "shared/common\nshared/extra")

# A missing or ambiguous match must not fall back to another target's command.
function(check_rejected_directory path count)
  execute_process(COMMAND "${PROG}" --check --compdb "${_build}" --module-object-dir "${path}" "${SOURCE_DIR}/cases.cppm"
    RESULT_VARIABLE rc ERROR_VARIABLE error)
  if(NOT rc EQUAL 1 OR NOT error MATCHES "expected one compile command for .*cases[.]cppm.*found ${count}")
    message(FATAL_ERROR "Expected a diagnostic for ${count} matching commands under ${path}. Got ${rc}: ${error}")
  endif()
endfunction()

if(PROBE_GENERATOR STREQUAL "Ninja")
  check_rejected_directory("${_build}/missing" 0)
  check_rejected_directory("${_build}" 2)
endif()
