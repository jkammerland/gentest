if(NOT DEFINED SOURCE_DIR OR "${SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationCrossPrimary.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationCrossPrimary.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationCrossPrimary.cmake: GENTEST_SOURCE_DIR not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")
include("${GENTEST_SOURCE_DIR}/cmake/gentest/CodegenToolchain.cmake")

if(NOT GENERATOR STREQUAL "Ninja")
  gentest_skip_test("cross-primary module registration regression: single-config Ninja is required")
  return()
endif()

gentest_make_compact_fixture_work_dir(_work_dir
  PREFIX mrcp
  SOURCE_DIR "${SOURCE_DIR}"
  EXTRA_KEY "module_registration_cross_primary")
set(_src_dir "${_work_dir}/s")
set(_build_dir "${_work_dir}/b")
set(_negative_build_dir "${_work_dir}/n")
gentest_remove_fixture_path("${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")
file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")
gentest_make_compact_fixture_source_link(_gentest_source_dir
  WORK_DIR "${_work_dir}"
  SOURCE_DIR "${GENTEST_SOURCE_DIR}"
  STEM "g")

gentest_resolve_clang_fixture_compilers(_effective_c_compiler _effective_cxx_compiler)
if(NOT _effective_c_compiler OR NOT _effective_cxx_compiler)
  gentest_skip_test("cross-primary module registration regression: no usable C/C++ compiler pair was provided")
  return()
endif()
gentest_find_supported_ninja(_supported_ninja _supported_ninja_reason)
if(NOT _supported_ninja)
  gentest_skip_test("cross-primary module registration regression: ${_supported_ninja_reason}")
  return()
endif()

set(_cmake_cache_args
  -DGENTEST_CODEGEN_INCREMENTAL=ON
  "-DGENTEST_SOURCE_DIR=${_gentest_source_dir}"
  "-DCMAKE_C_COMPILER=${_effective_c_compiler}"
  "-DCMAKE_CXX_COMPILER=${_effective_cxx_compiler}"
  "-DCMAKE_MAKE_PROGRAM=${_supported_ninja}")
if(DEFINED LLVM_DIR AND NOT "${LLVM_DIR}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DLLVM_DIR=${LLVM_DIR}")
endif()
if(DEFINED Clang_DIR AND NOT "${Clang_DIR}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DClang_DIR=${Clang_DIR}")
endif()
if(DEFINED PROG AND NOT "${PROG}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}")
endif()
gentest_find_clang_scan_deps(_clang_scan_deps "${_effective_cxx_compiler}")
if(NOT "${_clang_scan_deps}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_clang_scan_deps}")
endif()
if(DEFINED BUILD_TYPE AND NOT "${BUILD_TYPE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}")
endif()
# Count private precompiles independently of CMake module sharing.
list(APPEND _cmake_cache_args "-DGENTEST_CODEGEN_SHARE_MODULES=OFF")
gentest_append_public_modules_cache_arg(_cmake_cache_args)
gentest_append_windows_path_budget_cache_args(_cmake_cache_args)
include("${CMAKE_CURRENT_LIST_DIR}/FixturePrefixContext.cmake")
gentest_fixture_prefix_cache_args(_prefix_cache_args _cmake_cache_args)
list(APPEND _cmake_cache_args ${_prefix_cache_args})

gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${_src_dir}" -B "${_build_dir}" ${_cmake_cache_args}
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)
gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" -E env GENTEST_CODEGEN_LOG_PRECOMPILE=1
    "${CMAKE_COMMAND}" --build "${_build_dir}" --target module_registration_cross_primary_tests
  OUTPUT_VARIABLE _build_log
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

# Mock inspection and registration must share each dependency precompile.
foreach(_module IN ITEMS gentest gentest.story116.fixture_provider)
  string(REPLACE "." "[.]" _pattern "${_module}")
  string(REGEX MATCHALL "module precompile command for '${_pattern}'" _matches "${_build_log}")
  list(LENGTH _matches _count)
  if(NOT _count EQUAL 1)
    message(FATAL_ERROR "Expected one precompile for ${_module}, found ${_count}.\n${_build_log}")
  endif()
endforeach()

file(GLOB _manifests "${_build_dir}/generated/*.mock_manifest.json")
list(LENGTH _manifests _count)
if(NOT _count EQUAL 1)
  message(FATAL_ERROR "Expected one mock manifest, found ${_count}")
endif()
file(READ "${_manifests}" _manifest)
string(JSON _schema GET "${_manifest}" schema)
string(JSON _mocks LENGTH "${_manifest}" mocks)
if(NOT _schema STREQUAL "gentest.mock_manifest.v1" OR NOT _mocks EQUAL 0)
  message(FATAL_ERROR "Expected an empty mock manifest, got ${_manifest}")
endif()

# Both module interfaces must be registered without header discovery reuse.
# Long Ninja commands can be emitted in batch files on Windows.
set(_registration_command "--module-registration-output|[.]codegen[.].*[.]rsp")
file(STRINGS "${_build_dir}/build.ninja" _commands REGEX "${_registration_command}")
if(CMAKE_HOST_WIN32)
  file(GLOB_RECURSE _batch_files "${_build_dir}/CMakeFiles/*.bat")
  foreach(_file IN LISTS _batch_files)
    file(STRINGS "${_file}" _batch REGEX "${_registration_command}")
    string(APPEND _commands "\n${_batch}")
  endforeach()
endif()
gentest_append_codegen_response_files(_commands "${_build_dir}")
string(REGEX MATCHALL "--module-registration-output" _outputs "${_commands}")
list(LENGTH _outputs _count)
if(NOT _count EQUAL 2)
  message(FATAL_ERROR "Expected two module registrations, found ${_count} in ${_build_dir}")
endif()
if(_commands MATCHES "--incremental" OR EXISTS "${_build_dir}/generated/.gentest-discovery")
  message(FATAL_ERROR "Named modules must bypass incremental discovery.\n${_commands}")
endif()

set(_exe "${_build_dir}/module_registration_cross_primary_tests")
if(CMAKE_HOST_WIN32)
  string(APPEND _exe ".exe")
endif()
gentest_check_run_or_fail(
  COMMAND "${_exe}" "--filter=story116/consumer/cross_primary/*"
  WORKING_DIRECTORY "${_build_dir}"
  STRIP_TRAILING_WHITESPACE)

gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" -G Ninja -S "${_src_dir}" -B "${_negative_build_dir}" ${_cmake_cache_args}
    -DSTORY116_NON_REEXPORT=ON
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)
execute_process(
  COMMAND "${CMAKE_COMMAND}" --build "${_negative_build_dir}" --target module_registration_cross_primary_tests
  WORKING_DIRECTORY "${_work_dir}"
  RESULT_VARIABLE _negative_rc
  OUTPUT_VARIABLE _negative_out
  ERROR_VARIABLE _negative_err
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_STRIP_TRAILING_WHITESPACE)
if(_negative_rc EQUAL 0)
  message(FATAL_ERROR "Expected a non-re-exported foreign fixture type to fail importer registration")
endif()
set(_negative_combined "${_negative_out}\n${_negative_err}")
set(_expected "fixture type 'story116::SharedState' is not reachable after importing named module 'gentest.story116.fixture_consumer'")
string(FIND "${_negative_combined}" "${_expected}" _expected_pos)
if(_expected_pos EQUAL -1)
  message(FATAL_ERROR "Expected focused non-re-export diagnostic '${_expected}'.\n${_negative_combined}")
endif()

gentest_cleanup_compact_fixture_source_link("${_gentest_source_dir}")
message(STATUS "Cross-primary module registration regression passed")
