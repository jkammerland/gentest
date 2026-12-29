cmake_minimum_required(VERSION 3.31)

# Included by CheckPackageConsumer.cmake after its install and consumer checks.
# Build the examples against that installation, first together and then alone.
# An installation with modules builds the module example, and one without builds the rest.
set(_examples_source "${_work_dir}/examples")
set(_examples_build "${_work_dir}/e")
file(COPY "${SOURCE_DIR}/examples/" DESTINATION "${_examples_source}")

set(_example_cache_args ${_cmake_cache_args}
  "-DCMAKE_PREFIX_PATH=${_install_prefix}"
  "-D${_consumer_dir_var}=${_config_dir}")
if(PACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE)
  list(APPEND _example_cache_args "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}")
endif()
if(NOT _producer_fmt_dir STREQUAL "")
  list(APPEND _example_cache_args "-Dfmt_DIR=${_producer_fmt_dir}")
endif()

set(_example_build_args)
set(_example_ctest_args --output-on-failure --no-tests=error)
set(_example_config_dir "")
if(NOT "${_effective_build_config}" STREQUAL "")
  list(APPEND _example_build_args --config "${_effective_build_config}")
  list(APPEND _example_ctest_args -C "${_effective_build_config}")
  set(_example_config_dir "${_effective_build_config}/")
endif()

if(PACKAGE_TEST_USE_MODULES)
  set(_examples 10_hello_modules)
  set(_together_target --target hello_modules_tests)
  set(_together_tests "${_examples_build}/10_hello_modules")
else()
  file(GLOB _examples RELATIVE "${_examples_source}" "${_examples_source}/[0-9][0-9]_*")
  set(_together_target)
  set(_together_tests "${_examples_build}")
endif()

# These depend on the toolchain or on Boost.
set(_optional_examples 10_hello_modules 16_udp_ring)
if(NOT EXISTS "${_config_dir}/gentestHarnessTargets.cmake")
  list(APPEND _optional_examples 15_network_harness)
endif()

# Containers often deny the namespaces that the harness needs, so harness.yml runs those examples.
run_or_fail(COMMAND "${CMAKE_COMMAND}" ${_cmake_generator_args}
  -S "${_examples_source}" -B "${_examples_build}" ${_example_cache_args})
run_or_fail(COMMAND "${CMAKE_COMMAND}" --build "${_examples_build}" ${_together_target} ${_example_build_args})
run_or_fail(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${_together_tests}" ${_example_ctest_args} -LE harness)

foreach(_example IN LISTS _examples)
  if(NOT EXISTS "${_examples_build}/${_example}/cmake_install.cmake")
    if(PACKAGE_TEST_USE_MODULES OR NOT _example IN_LIST _optional_examples)
      message(FATAL_ERROR "The examples project skipped ${_example}")
    endif()
    continue()
  endif()

  # A build of its own shows whether an example relies on what the examples project found.
  message(STATUS "Build and validate example: ${_example}")
  set(_example_build "${_work_dir}/a/${_example}")
  run_or_fail(COMMAND "${CMAKE_COMMAND}" ${_cmake_generator_args}
    -S "${_examples_source}/${_example}" -B "${_example_build}" ${_example_cache_args})
  run_or_fail(COMMAND "${CMAKE_COMMAND}" --build "${_example_build}" ${_example_build_args})

  # Discovery executes each case separately. The harness examples only have to register some.
  # CTest ignores --no-tests=error when it lists, so look at the number.
  set(_example_list_only FALSE)
  if(_example MATCHES "_network_harness$|_udp_ring$")
    set(_example_list_only TRUE)
    execute_process(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${_example_build}" ${_example_ctest_args} -N
      OUTPUT_VARIABLE _registered)
    if(NOT _registered MATCHES "Total Tests: [1-9]")
      message(FATAL_ERROR "${_example} registers no tests:\n${_registered}")
    endif()
  else()
    run_or_fail(COMMAND "${CMAKE_CTEST_COMMAND}" --test-dir "${_example_build}" ${_example_ctest_args})
  endif()

  # The notification example has plain programs and no test executable.
  if(_example STREQUAL "13_notifications")
    continue()
  endif()

  # Compare exact resolved names, so missing annotations cannot silently pass.
  string(SUBSTRING "${_example}" 3 -1 _example_name)
  set(_example_exe "${_example_build}/${_example_config_dir}${_example_name}_tests${_exe_ext}")
  execute_process(COMMAND "${_example_exe}" --list-tests --no-color
    RESULT_VARIABLE _list_rc OUTPUT_VARIABLE _actual ERROR_VARIABLE _list_error)
  if(NOT "${_list_rc}" STREQUAL "0")
    message(FATAL_ERROR "${_example} inventory failed: ${_list_rc}: ${_list_error}")
  endif()
  file(READ "${_examples_source}/${_example}/expected_tests.txt" _expected)
  string(REPLACE "\r\n" "\n" _actual "${_actual}")
  string(REPLACE "\r\n" "\n" _expected "${_expected}")
  if(NOT _actual STREQUAL _expected)
    message(FATAL_ERROR "${_example} inventory mismatch. Expected:\n${_expected}Actual:\n${_actual}")
  endif()
  if(_example_list_only)
    continue()
  endif()

  # A run of the whole program exercises shared fixture lifetimes, per-case
  # mock expectations, repetition, and shuffle.
  set(_example_run_args)
  if(_example_name STREQUAL "measured" OR _example_name STREQUAL "recording")
    set(_example_run_args --bench-epochs=3 --bench-warmup=1
      --bench-min-epoch-time-s=0.0001 --bench-min-total-time-s=0
      --bench-max-total-time-s=0.02)
  endif()
  run_or_fail(COMMAND "${_example_exe}" --repeat=2 --shuffle --seed 123 --no-color ${_example_run_args})
  if(_example_name MATCHES "^(measured|metadata|recording)$")
    run_or_fail(COMMAND "${Python3_EXECUTABLE}"
      "${SOURCE_DIR}/tests/scripts/check_example_reports.py"
      "${_example_exe}" "${_example_name}" "${_example_build}/reports")
  endif()
endforeach()
