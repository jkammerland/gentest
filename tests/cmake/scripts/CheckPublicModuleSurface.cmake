# Requires:
#  -DSOURCE_DIR=<fixture source dir>
#  -DBUILD_ROOT=<path to parent build dir>
#  -DGENTEST_SOURCE_DIR=<path to gentest source tree>
#  -DPUBLIC_MODULE_PRODUCER_ROOT=<shared producer from PublicModuleProducerFixture.cmake>
# Optional:
#  -DLLVM_DIR=<llvm cmake dir>
#  -DClang_DIR=<clang cmake dir>

if(NOT DEFINED SOURCE_DIR OR "${SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckPublicModuleSurface.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckPublicModuleSurface.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckPublicModuleSurface.cmake: GENTEST_SOURCE_DIR not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/PublicModuleProducer.cmake")

set(_work_dir "${BUILD_ROOT}/public_module_surface")
set(_src_dir "${_work_dir}/src")
set(_consumer_build_dir "${_work_dir}/consumer")
file(REMOVE_RECURSE "${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")
file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")

gentest_public_module_toolchain()
if(NOT _pm_skip_reason STREQUAL "")
  gentest_skip_test("public module surface regression: ${_pm_skip_reason}")
  return()
endif()
# The fixture setup installs the modules-ON producer shared with
# gentest_codegen_public_module_imports.
gentest_require_public_module_producer()
set(_install_prefix "${_pm_install_prefix}")
gentest_public_module_dependency_cache_args(_producer_dependency_args)

set(_common_cache_args
  "-DCMAKE_MAKE_PROGRAM=${_ninja}"
  "-DCMAKE_C_COMPILER=${_clang}"
  "-DCMAKE_CXX_COMPILER=${_clangxx}"
  "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_target_scan_deps}")
gentest_resolve_fixture_build_type(_effective_build_type "${_clangxx}" "${BUILD_TYPE}")
if(NOT "${_effective_build_type}" STREQUAL "")
  list(APPEND _common_cache_args "-DCMAKE_BUILD_TYPE=${_effective_build_type}")
endif()
gentest_append_windows_native_llvm_cache_args(_common_cache_args "${_clangxx}" ${_common_cache_args})
gentest_append_host_apple_sysroot(_common_cache_args)

# Exercise the native compiler path even when CI exports a host override.
if(CMAKE_HOST_SYSTEM_NAME MATCHES "^(Linux|Windows)$" AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
  unset(ENV{GENTEST_CODEGEN_HOST_CLANG})
  if(CMAKE_HOST_WIN32)
    list(APPEND _common_cache_args "-DGENTEST_CODEGEN_SHARE_MODULES=ON")
  endif()
endif()

message(STATUS "Configure public module consumer fixture...")
gentest_check_run_or_fail(
  COMMAND
    "${CMAKE_COMMAND}"
    -G Ninja
    -S "${_src_dir}"
    -B "${_consumer_build_dir}"
    ${_common_cache_args}
    ${_producer_dependency_args}
    "-DCMAKE_PREFIX_PATH=${_install_prefix}"
    "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}"
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)
gentest_assert_windows_native_llvm_cache_args(
  "${_consumer_build_dir}" "${_clangxx}" "public module surface consumer")

message(STATUS "Build public module consumer fixture...")
gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" -E env GENTEST_CODEGEN_LOG_PRECOMPILE=1
    "${CMAKE_COMMAND}" --build "${_consumer_build_dir}" --target public_module_surface
  OUTPUT_VARIABLE _build_log
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

if(EXISTS "${_consumer_build_dir}/expect_shared_module")
  if(NOT _build_log MATCHES "using CMake module 'gentest'" OR
     _build_log MATCHES "module precompile command for 'gentest'")
    message(FATAL_ERROR "Expected discovery to reuse the installed module.\n${_build_log}")
  endif()

  gentest_check_run_or_fail(
    COMMAND "${CMAKE_COMMAND}" --build "${_consumer_build_dir}" --target public_module_surface
    WORKING_DIRECTORY "${_work_dir}"
    OUTPUT_VARIABLE _noop_log)
  if(NOT _noop_log MATCHES "no work to do")
    message(FATAL_ERROR "Unexpected work after sharing the module.\n${_noop_log}")
  endif()
endif()

set(_exe "${_consumer_build_dir}/public_module_surface${CMAKE_EXECUTABLE_SUFFIX}")
gentest_check_run_or_fail(
  COMMAND "${_exe}"
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

function(gentest_expect_generated_boundary file required_include)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "Expected generated public-module artifact '${file}' to exist")
  endif()
  file(READ "${file}" _generated_text)
  string(FIND "${_generated_text}" "${required_include}" _required_pos)
  if(_required_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected generated public-module artifact '${file}' to contain '${required_include}'.\n${_generated_text}")
  endif()
  foreach(_rejected IN ITEMS
      "#include \"gentest/detail/fixture_runtime.h\""
      "#include \"gentest/detail/registry_runtime.h\"")
    string(FIND "${_generated_text}" "${_rejected}" _rejected_pos)
    if(NOT _rejected_pos EQUAL -1)
      message(FATAL_ERROR
        "Generated public-module artifact '${file}' should not include '${_rejected}'.\n${_generated_text}")
    endif()
  endforeach()
endfunction()

gentest_expect_generated_boundary(
  "${_consumer_build_dir}/gentest_codegen/tu_0000_cases.registration.gentest.cpp"
  "#include \"gentest/detail/generated_runtime.h\"")
foreach(_suffix IN ITEMS registration.gentest.cpp gentest.h)
  gentest_expect_generated_boundary(
    "${_consumer_build_dir}/gentest_codegen/tu_0004_standard_fixture.${_suffix}"
    "#include \"gentest/detail/generated_runtime.h\"")
  foreach(_unit IN ITEMS tu_0001_sync_cases tu_0003_local_cases)
    set(_path "${_consumer_build_dir}/gentest_codegen/${_unit}.${_suffix}")
    gentest_expect_generated_boundary("${_path}" "#include \"gentest/detail/registration_runtime.h\"")
    if(_unit STREQUAL "tu_0003_local_cases")
      gentest_expect_generated_boundary("${_path}" "#include \"gentest/detail/fixture_storage.h\"")
    endif()
    file(READ "${_path}" _text)
    foreach(_rejected IN ITEMS "gentest/async.h" "gentest/detail/generated_runtime.h" "gentest_async_local_teardown_guard")
      string(FIND "${_text}" "${_rejected}" _pos)
      if(NOT _pos EQUAL -1)
        message(FATAL_ERROR "Unexpected '${_rejected}' in synchronous registration '${_path}'")
      endif()
    endforeach()
  endforeach()
endforeach()

gentest_check_run_or_fail(
  COMMAND "${_exe}" --list-json
  WORKING_DIRECTORY "${_work_dir}"
  OUTPUT_VARIABLE _inventory)
foreach(_case IN ITEMS "sync_cases/typed<int>" "sync_cases/typed<long>" "local_cases/add(1)" "local_cases/add(2)" "standard_fixture/visit")
  string(FIND "${_inventory}" "public_module_surface/${_case}" _pos)
  if(_pos EQUAL -1)
    message(FATAL_ERROR "Missing registered case '${_case}' in ${_inventory}")
  endif()
endforeach()

set(_generated_header "${_consumer_build_dir}/gentest_codegen/tu_0000_cases.gentest.h")
gentest_expect_generated_boundary(
  "${_generated_header}"
  "#include \"gentest/detail/generated_runtime.h\"")
file(READ "${_generated_header}" _generated_header_text)
string(FIND "${_generated_header_text}" "#include \"gentest/async.h\"" _generated_async_pos)
if(_generated_async_pos EQUAL -1)
  message(FATAL_ERROR
    "Generated public-module registration header contains async cases and should require async support.\n${_generated_header_text}")
endif()

function(gentest_expect_public_module_hidden_target target expected_api_pattern)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${_consumer_build_dir}" --target "${target}"
    WORKING_DIRECTORY "${_work_dir}"
    RESULT_VARIABLE _hidden_rc
    OUTPUT_VARIABLE _hidden_out
    ERROR_VARIABLE _hidden_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(_hidden_rc EQUAL 0)
    message(FATAL_ERROR
      "Public module target '${target}' should not compile; generated-runtime detail APIs must stay hidden.\n"
      "--- stdout ---\n${_hidden_out}\n--- stderr ---\n${_hidden_err}")
  endif()

  set(_hidden_all_output "${_hidden_out}\n${_hidden_err}")
  if(NOT _hidden_all_output MATCHES "gentest::detail"
     OR NOT _hidden_all_output MATCHES "${expected_api_pattern}")
    message(FATAL_ERROR
      "Public module target '${target}' failed, but not with the expected hidden API diagnostic.\n"
      "Expected output to mention gentest::detail and '${expected_api_pattern}'.\n"
      "--- stdout ---\n${_hidden_out}\n--- stderr ---\n${_hidden_err}")
  endif()
endfunction()

gentest_expect_public_module_hidden_target(public_module_hides_register_cases "register_cases")
gentest_expect_public_module_hidden_target(public_module_hides_snapshot_registered_cases "snapshot_registered_cases")
gentest_expect_public_module_hidden_target(public_module_hides_shared_fixture_scope "SharedFixtureScope")
gentest_expect_public_module_hidden_target(public_module_hides_register_shared_fixture "register_shared_fixture|SharedFixtureScope")

message(STATUS "Observed public module surface consumer success")
