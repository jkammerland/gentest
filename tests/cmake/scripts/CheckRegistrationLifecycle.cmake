include("${CMAKE_CURRENT_LIST_DIR}/PublicModuleProducer.cmake")
gentest_public_module_toolchain()
if(NOT _pm_skip_reason STREQUAL "")
  gentest_skip_test("registration lifecycle: ${_pm_skip_reason}")
  return()
endif()
gentest_public_module_dependency_cache_args(_deps)

set(_work "${BUILD_ROOT}/lifecycle")
file(REMOVE_RECURSE "${_work}")
file(MAKE_DIRECTORY "${_work}")
file(TOUCH "${_work}/.gentest-lifecycle-workspace")
gentest_check_run_or_fail(
  WORKING_DIRECTORY "${_work}"
  COMMAND "${Python3_EXECUTABLE}" "${SOURCE_DIR}/tests/scripts/check_registration_lifecycle.py"
    --cmake "${CMAKE_COMMAND}" --ctest "${CMAKE_CTEST_COMMAND}" "${MODE}"
    "-DCMAKE_CXX_COMPILER=${_clangxx}" "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_target_scan_deps}"
    "-DCMAKE_MAKE_PROGRAM=${_ninja}" "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}" ${_deps}
    "-DCMAKE_PREFIX_PATH=${_pm_install_prefix}" "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}")
