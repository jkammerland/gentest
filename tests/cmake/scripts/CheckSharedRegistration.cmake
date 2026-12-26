include("${CMAKE_CURRENT_LIST_DIR}/PublicModuleProducer.cmake")

gentest_public_module_toolchain()
if(NOT _pm_skip_reason STREQUAL "")
  gentest_skip_test("shared registration: ${_pm_skip_reason}")
  return()
endif()
# Exercise the same lifecycle on older Clang with ordinary registration.
gentest_clang_major_version(_clang_major "${_clangxx}")
if(NOT _clang_major)
  message(FATAL_ERROR "Cannot determine Clang version for ${_clangxx}")
endif()
set(_expect_shared TRUE)
if(_clang_major LESS 21)
  set(_expect_shared FALSE)
endif()

gentest_require_public_module_producer()
gentest_public_module_dependency_cache_args(_deps)

set(_build "${BUILD_ROOT}/shared_registration")
file(REMOVE_RECURSE "${_build}")
set(_configure "${CMAKE_COMMAND}" -G Ninja -S "${SOURCE_DIR}" -B "${_build}"
    "-DCMAKE_CXX_COMPILER=${_clangxx}" "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_target_scan_deps}"
    "-DCMAKE_MAKE_PROGRAM=${_ninja}" "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}" ${_deps}
    "-DCMAKE_PREFIX_PATH=${_pm_install_prefix}" "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}")
set(_command "${CMAKE_COMMAND}" --build "${_build}" --target first second)

function(check_suite suite count shared expected_cases)
  set(directory "${_build}/${suite}")
  file(GLOB manifests "${directory}/generated/*.artifact_manifest.json")
  file(READ "${manifests}" manifest)

  string(JSON sources LENGTH "${manifest}" sources)
  string(JSON artifacts LENGTH "${manifest}" artifacts)
  if(NOT sources EQUAL count OR NOT artifacts EQUAL count)
    message(FATAL_ERROR "${suite}: expected ${count} interfaces, found ${sources} sources and ${artifacts} artifacts")
  endif()

  set(expected_modules lifecycle fallback)
  math(EXPR extra_count "${count} - 2")
  foreach(index RANGE 1 ${extra_count})
    list(APPEND expected_modules "extra${index}")
  endforeach()

  math(EXPR last "${count} - 1")
  foreach(index RANGE 0 ${last})
    string(JSON module GET "${manifest}" sources ${index} module)
    list(REMOVE_ITEM expected_modules "${module}")
    string(JSON path GET "${manifest}" sources ${index} registration_output)
    file(READ "${path}" importer)
    if(NOT importer MATCHES "import ${module};" OR importer MATCHES "import std;")
      message(FATAL_ERROR "Unexpected module imports in ${path}: ${importer}")
    endif()

    # Only the slot using a qualified chrono expression needs the full headers.
    if(shared AND NOT module STREQUAL "fallback")
      if(NOT importer MATCHES "import gentest_registration;" OR importer MATCHES "(generated|registration)_runtime[.]h")
        message(FATAL_ERROR "Expected shared registration in ${path}: ${importer}")
      endif()
    elseif(importer MATCHES "import gentest_registration;" OR NOT importer MATCHES "(generated|registration)_runtime[.]h")
      message(FATAL_ERROR "Expected header registration support in ${path}: ${importer}")
    endif()
  endforeach()

  if(expected_modules)
    message(FATAL_ERROR "${suite}: missing module registrations for ${expected_modules}")
  endif()

  gentest_check_run_or_fail(
    COMMAND "${directory}/${suite}" --kind=all --no-color --bench-epochs=1 --bench-warmup=0
      --bench-min-epoch-time-s=0.00001 --bench-min-total-time-s=0
    OUTPUT_VARIABLE result)
  if(NOT result MATCHES "Summary: passed ${expected_cases}/${expected_cases};" OR
      NOT result MATCHES "lifecycle/std::check" OR NOT result MATCHES "check_delay")
    message(FATAL_ERROR "Incomplete ${suite} execution: ${result}")
  endif()
endfunction()

# Inspect the actual compiler mappings. A stale BMI on disk does not imply reuse.
function(check_registration_reuse expected)
  foreach(suite IN ITEMS first second)
    set(objects "${_build}/${suite}/CMakeFiles/${suite}.dir/generated")
    file(GLOB maps "${objects}/tu_*_cases.registration.gentest.cpp.o.modmap")
    file(STRINGS "${maps}" ${suite}_mapping REGEX "gentest_registration=.*[.]bmi")
    if(NOT ${suite}_mapping)
      message(FATAL_ERROR "Missing installed registration BMI in ${maps}")
    endif()
  endforeach()
  if(expected AND NOT first_mapping STREQUAL second_mapping)
    message(FATAL_ERROR "Matching executables compiled separate registration modules")
  elseif(NOT expected AND first_mapping STREQUAL second_mapping)
    message(FATAL_ERROR "Incompatible executables reused a registration module")
  endif()
endfunction()

function(check_no_work)
  gentest_check_run_or_fail(COMMAND ${_command} OUTPUT_VARIABLE unchanged)
  if(NOT unchanged MATCHES "no work to do")
    message(FATAL_ERROR "Unexpected registration rebuild: ${unchanged}")
  endif()
endfunction()

# Sibling projects can each find the package. Building only the second
# must work even when the first directory owns the imported targets.
unset(ENV{GENTEST_CODEGEN_HOST_CLANG})
gentest_check_run_or_fail(COMMAND ${_configure} -DFIRST_COUNT=12 -DSIBLING_IMPORTS=ON -DSECOND_MODE=matching)
gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" --build "${_build}" --target second)
check_suite(second 13 ${_expect_shared} 18)
file(READ "${_build}/build.ninja" import_commands)
gentest_append_codegen_response_files(import_commands "${_build}")
string(REGEX MATCHALL "--cmake-module-map" import_commands "${import_commands}")
list(LENGTH import_commands importer_count)
if(NOT importer_count EQUAL 2)
  message(FATAL_ERROR "Expected both sibling suites to share discovery modules, found ${importer_count} commands")
endif()
if(EXISTS "${_build}/first/first")
  message(FATAL_ERROR "Building second also built first")
endif()
gentest_check_run_or_fail(COMMAND ${_command})
check_suite(first 12 ${_expect_shared} 17)
check_no_work()
if(_expect_shared)
  check_registration_reuse(TRUE)
endif()

# Six lifecycle cases, one chrono case and one case per extra interface.
gentest_check_run_or_fail(COMMAND ${_configure} -DFIRST_COUNT=12 -DSIBLING_IMPORTS=OFF -DSECOND_MODE=different)
gentest_check_run_or_fail(COMMAND ${_command})
check_suite(first 12 ${_expect_shared} 17)
check_suite(second 13 ${_expect_shared} 18)
check_no_work()

# A failed coroutine must still release the local fixture and both shared fixtures.
# The consumer reserves exit codes 2-4 for lifecycle errors after the runner returns.
execute_process(COMMAND "${_build}/first/first" --fail-async --kind=all --no-color --bench-epochs=1
    --bench-warmup=0 --bench-min-epoch-time-s=0.00001 --bench-min-total-time-s=0
    RESULT_VARIABLE status OUTPUT_VARIABLE output ERROR_VARIABLE error)
if(NOT status EQUAL 1 OR NOT output MATCHES "Summary: passed 16/17; failed 1;" OR NOT output MATCHES "std::check[(]1[)]")
  message(FATAL_ERROR "Unexpected async failure or teardown (exit ${status}): ${output}${error}")
endif()

# Edit the copied interface without reconfiguring. The next configure restores it.
file(APPEND "${_build}/src/first/extra1.cppm" "\nexport [[gentest::test]] void edited_case() {}\n")
gentest_check_run_or_fail(COMMAND ${_command})
check_suite(first 12 ${_expect_shared} 18)
check_no_work()

# Shrinking a suite retires both generated files, but leaves untracked files alone.
set(retired "${_build}/first/generated/tu_0011_extra10")
set(untracked "${_build}/first/generated/tu_0012_other.registration.gentest.cpp")
file(COPY_FILE "${retired}.registration.gentest.cpp" "${untracked}")
if(NOT EXISTS "${retired}.gentest.h")
  message(FATAL_ERROR "Missing generated header before removing extra10")
endif()
gentest_check_run_or_fail(COMMAND ${_configure} -DFIRST_COUNT=11)
gentest_check_run_or_fail(COMMAND ${_command})
if(EXISTS "${retired}.registration.gentest.cpp" OR EXISTS "${retired}.gentest.h" OR NOT EXISTS "${untracked}")
  message(FATAL_ERROR "Removing extra10 should retire only its importer and generated header")
endif()
check_suite(first 11 FALSE 16)
check_suite(second 13 ${_expect_shared} 18)

gentest_check_run_or_fail(COMMAND ${_configure} -DFIRST_COUNT=12)
gentest_check_run_or_fail(COMMAND ${_command})
check_suite(first 12 ${_expect_shared} 17)
check_no_work()

gentest_check_run_or_fail(COMMAND ${_command} --clean-first)
check_suite(first 12 ${_expect_shared} 17)
check_suite(second 13 ${_expect_shared} 18)
check_no_work()

if(_expect_shared)
  # Start with C++20 and C++23, then isolate just the exception setting.
  check_registration_reuse(FALSE)
  foreach(mode IN ITEMS matching no-exceptions)
    gentest_check_run_or_fail(COMMAND ${_configure} -DSECOND_MODE=${mode})
    gentest_check_run_or_fail(COMMAND ${_command})
    check_suite(first 12 TRUE 17)
    check_suite(second 13 TRUE 18)
    check_no_work()
    if(mode STREQUAL "matching")
      check_registration_reuse(TRUE)
    else()
      check_registration_reuse(FALSE)
    endif()
  endforeach()
endif()

execute_process(COMMAND "${PROG}" --shared-registration --tu-out-dir "${_build}/invalid/cli"
    "${SOURCE_DIR}/suite/cases.cppm" -- -std=c++20
  RESULT_VARIABLE status ERROR_VARIABLE error)
if(status EQUAL 0 OR NOT error MATCHES "--shared-registration requires --module-registration-output")
  message(FATAL_ERROR "Expected a diagnostic for missing module registration outputs: ${error}")
endif()
