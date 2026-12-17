include("${CMAKE_CURRENT_LIST_DIR}/PublicModuleProducer.cmake")

gentest_public_module_toolchain()
if(NOT _pm_skip_reason STREQUAL "")
  gentest_skip_test("shared registration: ${_pm_skip_reason}")
  return()
endif()
gentest_require_public_module_producer()
gentest_public_module_dependency_cache_args(_deps)

set(_build "${BUILD_ROOT}/shared_registration")
file(REMOVE_RECURSE "${_build}")
set(_configure "${CMAKE_COMMAND}" -G Ninja -S "${SOURCE_DIR}"
    "-DCMAKE_CXX_COMPILER=${_clangxx}" "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_target_scan_deps}"
    "-DCMAKE_MAKE_PROGRAM=${_ninja}" "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}" ${_deps}
    "-DCMAKE_PREFIX_PATH=${_pm_install_prefix}" "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}")
gentest_check_run_or_fail(COMMAND ${_configure} -B "${_build}")
if(EXISTS "${_build}/no_std_module")
  gentest_skip_test("shared registration requires a standard library module")
  return()
endif()

# The unmodified target must still use the header path in the same project.
set(_command "${CMAKE_COMMAND}" --build "${_build}" --target first second ordinary)
gentest_check_run_or_fail(COMMAND ${_command})
foreach(suite IN ITEMS first second ordinary)
  file(READ "${_build}/${suite}/generated/tu_0000_cases.registration.gentest.cpp" importer)
  if(suite STREQUAL "ordinary")
    if(importer MATCHES "import gentest_registration" OR NOT importer MATCHES "generated_runtime[.]h")
      message(FATAL_ERROR "Default registration changed: ${importer}")
    endif()
  elseif(NOT importer MATCHES "import gentest_registration;" OR importer MATCHES "generated_runtime[.]h")
    message(FATAL_ERROR "Expected shared registration for ${suite}: ${importer}")
  endif()

  gentest_check_run_or_fail(
    COMMAND "${_build}/${suite}/${suite}" --kind=all --no-color --bench-epochs=1 --bench-warmup=0
      --bench-min-epoch-time-s=0.00001 --bench-min-total-time-s=0
    OUTPUT_VARIABLE result)
  if(NOT result MATCHES "Summary: passed 6/6;")
    message(FATAL_ERROR "Incomplete ${suite} execution: ${result}")
  endif()
endforeach()

gentest_check_run_or_fail(COMMAND ${_command} OUTPUT_VARIABLE unchanged)
if(NOT unchanged MATCHES "no work to do")
  message(FATAL_ERROR "Unexpected shared registration rebuild: ${unchanged}")
endif()

# Reject unsupported setups at configure time, before an importer could be built.
function(expect_configuration_error name diagnostic)
  execute_process(COMMAND ${_configure} -B "${_build}/invalid/${name}" "-DINVALID_CASE=${name}" ${ARGN}
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
  if(status EQUAL 0 OR NOT error MATCHES "${diagnostic}")
    message(FATAL_ERROR "Unexpected ${name} result: ${output}\n${error}")
  endif()
endfunction()
expect_configuration_error(no_std "import std support")
expect_configuration_error(wrong_target "gentest_add_registration_module")
expect_configuration_error(missing_target "requires a target")
expect_configuration_error(old_generator "--shared-registration" "-DGENTEST_CODEGEN_EXECUTABLE=${CMAKE_COMMAND}")

execute_process(COMMAND "${PROG}" --shared-registration --tu-out-dir "${_build}/invalid/cli"
    "${SOURCE_DIR}/suite/cases.cppm" -- -std=c++23
  RESULT_VARIABLE status ERROR_VARIABLE error)
if(status EQUAL 0 OR NOT error MATCHES "--shared-registration requires --module-registration-output")
  message(FATAL_ERROR "Expected a diagnostic for missing module registration outputs: ${error}")
endif()
