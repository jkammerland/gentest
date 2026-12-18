if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckMesonWrapConsumer.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT)
  message(FATAL_ERROR "CheckMesonWrapConsumer.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED PROG OR "${PROG}" STREQUAL "")
  message(FATAL_ERROR "CheckMesonWrapConsumer.cmake: PROG not set")
endif()

if(WIN32)
  message(STATUS "GENTEST_SKIP_TEST: Skipping Meson wrap consumer check on Windows.")
  return()
endif()

find_program(_meson NAMES meson)
if(NOT _meson)
  message(STATUS "GENTEST_SKIP_TEST: meson not found")
  return()
endif()

set(_codegen "${PROG}")
if(NOT IS_ABSOLUTE "${_codegen}")
  get_filename_component(_codegen "${_codegen}" REALPATH BASE_DIR "${CMAKE_BINARY_DIR}")
endif()
if(NOT EXISTS "${_codegen}")
  message(FATAL_ERROR "CheckMesonWrapConsumer.cmake: resolved codegen path does not exist: ${_codegen}")
endif()

set(_gentest_clang_search_paths
  /usr/lib64/llvm23/bin
  /usr/lib64/llvm22/bin
  /usr/lib64/llvm21/bin
  /usr/lib64/llvm20/bin
  /usr/lib/llvm-23/bin
  /usr/lib/llvm-22/bin
  /usr/lib/llvm-21/bin
  /usr/lib/llvm-20/bin
  /usr/bin
  /bin)

find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++
  PATHS ${_gentest_clang_search_paths}
  NO_DEFAULT_PATH)
if(NOT _clang_cxx)
  find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
endif()
if(NOT _clang_cxx)
  message(STATUS "GENTEST_SKIP_TEST: clang++ not found; skipping Meson wrap consumer check.")
  return()
endif()

find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang
  PATHS ${_gentest_clang_search_paths}
  NO_DEFAULT_PATH)
if(NOT _clang_cc)
  find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang)
endif()
if(NOT _clang_cc)
  message(STATUS "GENTEST_SKIP_TEST: clang not found; skipping Meson wrap consumer check.")
  return()
endif()

string(MD5 _scratch_hash "${BUILD_ROOT}")
set(_scratch_base "")
foreach(_candidate IN ITEMS "/tmp" "/dev/shm")
  if(EXISTS "${_candidate}")
    set(_probe_dir "${_candidate}/gentest_meson_wrap_probe_${_scratch_hash}")
    set(_probe_file "${_probe_dir}/probe_true")
    file(MAKE_DIRECTORY "${_probe_dir}")
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different /bin/true "${_probe_file}"
      RESULT_VARIABLE _probe_copy_rc
      OUTPUT_QUIET
      ERROR_QUIET)
    if(_probe_copy_rc EQUAL 0)
      execute_process(
        COMMAND chmod +x "${_probe_file}"
        RESULT_VARIABLE _probe_chmod_rc
        OUTPUT_QUIET
        ERROR_QUIET)
      if(_probe_chmod_rc EQUAL 0)
        execute_process(
          COMMAND "${_probe_file}"
          RESULT_VARIABLE _probe_run_rc
          OUTPUT_QUIET
          ERROR_QUIET)
      else()
        set(_probe_run_rc 1)
      endif()
      file(REMOVE_RECURSE "${_probe_dir}")
      if(_probe_run_rc EQUAL 0)
        set(_scratch_base "${_candidate}")
        break()
      endif()
    else()
      file(REMOVE_RECURSE "${_probe_dir}")
    endif()
  endif()
endforeach()
if("${_scratch_base}" STREQUAL "")
  foreach(_candidate IN ITEMS "/tmp" "/dev/shm")
    if(EXISTS "${_candidate}")
      set(_probe_file "${_candidate}/gentest_meson_wrap_probe_${_scratch_hash}")
      execute_process(
        COMMAND "${CMAKE_COMMAND}" -E touch "${_probe_file}"
        RESULT_VARIABLE _probe_rc
        OUTPUT_QUIET
        ERROR_QUIET)
      if(_probe_rc EQUAL 0)
        file(REMOVE "${_probe_file}")
        set(_scratch_base "${_candidate}")
        break()
      endif()
    endif()
  endforeach()
endif()
if("${_scratch_base}" STREQUAL "")
  message(STATUS "GENTEST_SKIP_TEST: no writable scratch root available for Meson wrap consumer check")
  return()
endif()

set(_scratch_root "${_scratch_base}/gentest_meson_wrap_consumer_${_scratch_hash}")
file(REMOVE_RECURSE "${_scratch_root}")
file(MAKE_DIRECTORY "${_scratch_root}")
file(MAKE_DIRECTORY "${_scratch_root}/workspace/subprojects")
file(MAKE_DIRECTORY "${_scratch_root}/workspace/subprojects/gentest")
file(MAKE_DIRECTORY "${_scratch_root}/workspace/tmp")

file(COPY
  "${SOURCE_DIR}/tests/downstream/meson_wrap_consumer/meson.build"
  "${SOURCE_DIR}/tests/downstream/meson_wrap_consumer/meson_options.txt"
  DESTINATION "${_scratch_root}/workspace")
file(COPY
  "${SOURCE_DIR}/tests/downstream/meson_wrap_consumer/tests"
  DESTINATION "${_scratch_root}/workspace")

# An unrelated header shares the include directory with both suites.
set(_unrelated "${_scratch_root}/workspace/tests/unrelated.hpp")
file(WRITE "${_unrelated}" "#pragma once\n")
set(_tracked "${_scratch_root}/workspace/tests/tracked.hpp")
file(WRITE "${_tracked}" "#define TRACKED_CASE tracked_before\n")
file(APPEND "${_scratch_root}/workspace/tests/header_only_cases.hpp"
     "\n#include \"tracked.hpp\"\nnamespace downstream { [[gentest::test]] inline void TRACKED_CASE() {} }\n")

set(_subproject_root "${_scratch_root}/workspace/subprojects/gentest")
file(COPY "${SOURCE_DIR}/meson.build" DESTINATION "${_subproject_root}")
file(COPY "${SOURCE_DIR}/meson_options.txt" DESTINATION "${_subproject_root}")
file(COPY "${SOURCE_DIR}/meson" DESTINATION "${_subproject_root}")
file(COPY "${SOURCE_DIR}/include" DESTINATION "${_subproject_root}")
file(COPY "${SOURCE_DIR}/src" DESTINATION "${_subproject_root}")
file(COPY "${SOURCE_DIR}/tools/supervise" DESTINATION "${_subproject_root}/tools")
file(MAKE_DIRECTORY "${_subproject_root}/tests")
file(MAKE_DIRECTORY "${_subproject_root}/third_party")
file(COPY "${SOURCE_DIR}/third_party/include" DESTINATION "${_subproject_root}/third_party")

set(_out_dir "${_scratch_root}/workspace/build")

set(_meson_env
  "GENTEST_CODEGEN_LOG_CACHE=1"
  "CC=${_clang_cc}"
  "CXX=${_clang_cxx}"
  "TMPDIR=${_scratch_root}/workspace/tmp")

set(_setup_args
  setup "${_out_dir}" "${_scratch_root}/workspace" "--wipe"
  "-Dgentest_codegen_path=${_codegen}"
  "-Dgentest_codegen_host_clang=${_clang_cxx}")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}" ${_setup_args}
  WORKING_DIRECTORY "${_scratch_root}/workspace"
  RESULT_VARIABLE _setup_rc
  OUTPUT_VARIABLE _setup_out
  ERROR_VARIABLE _setup_err)
if(NOT _setup_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson wrap consumer setup failed.\n"
    "stdout:\n${_setup_out}\n"
    "stderr:\n${_setup_err}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}" compile -C "${_out_dir}" -v gentest_downstream_header_mocks
  WORKING_DIRECTORY "${_scratch_root}/workspace"
  RESULT_VARIABLE _mock_build_rc
  OUTPUT_VARIABLE _mock_build_out
  ERROR_VARIABLE _mock_build_err)
if(NOT _mock_build_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson wrap consumer mock target compile failed.\n"
    "stdout:\n${_mock_build_out}\n"
    "stderr:\n${_mock_build_err}")
endif()

set(_meson_header_dir "${_out_dir}/subprojects/gentest/meson/textual")
foreach(_expected_mock_file IN ITEMS
    "${_meson_header_dir}/downstream_header_mocks.gentest.h"
    "${_meson_header_dir}/downstream_header_mocks_anchor.cpp"
    "${_meson_header_dir}/downstream_header_mocks_mock_registry.hpp"
    "${_meson_header_dir}/downstream_header_mocks_mock_impl.hpp"
    "${_meson_header_dir}/gentest_downstream_mocks.hpp")
  if(NOT EXISTS "${_expected_mock_file}")
    message(FATAL_ERROR
      "Building the Meson mock target alone did not produce expected artifact '${_expected_mock_file}'.\n"
      "stdout:\n${_mock_build_out}\n"
      "stderr:\n${_mock_build_err}")
  endif()
endforeach()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}" compile -C "${_out_dir}" -v gentest_downstream_header
  WORKING_DIRECTORY "${_scratch_root}/workspace"
  RESULT_VARIABLE _build_rc
  OUTPUT_VARIABLE _build_out
  ERROR_VARIABLE _build_err)
if(NOT _build_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson wrap consumer compile failed.\n"
    "stdout:\n${_build_out}\n"
    "stderr:\n${_build_err}")
endif()

foreach(_expected_file IN ITEMS
    "${_meson_header_dir}/downstream_header_mocks_anchor.cpp"
    "${_meson_header_dir}/downstream_header_mocks_mock_registry.hpp"
    "${_meson_header_dir}/downstream_header_mocks_mock_impl.hpp"
    "${_meson_header_dir}/gentest_downstream_mocks.hpp"
    "${_meson_header_dir}/tu_0000_downstream_header_cases.header_registration.gentest.cpp"
    "${_meson_header_dir}/gentest_downstream_header.artifact_manifest.json")
  if(NOT EXISTS "${_expected_file}")
    message(FATAL_ERROR
      "Meson wrap consumer build did not produce expected artifact '${_expected_file}'.\n"
      "stdout:\n${_build_out}\n"
      "stderr:\n${_build_err}")
  endif()
endforeach()

set(_combined_build_log "${_mock_build_out}\n${_mock_build_err}\n${_build_out}\n${_build_err}")
set(_authored_source "${_scratch_root}/workspace/tests/cases.cpp")
string(REGEX MATCHALL "-c[ \t\r\n]+${_authored_source}" _authored_compile_matches "${_combined_build_log}")
list(LENGTH _authored_compile_matches _authored_compile_count)
if(NOT _authored_compile_count EQUAL 1)
  message(FATAL_ERROR
    "Meson must compile the authored cases.cpp exactly once; found ${_authored_compile_count} compile commands.\n"
    "${_combined_build_log}")
endif()
foreach(_expected_depfile_flag IN ITEMS
    "--depfile"
    "--artifact-manifest"
    "--header-registration-output"
    "--scan-slot-kind"
    "--compile-context-id"
    "downstream_header_mocks_mock_codegen.d"
    "downstream_header.gentest.d")
  string(FIND "${_combined_build_log}" "${_expected_depfile_flag}" _depfile_flag_pos)
  if(_depfile_flag_pos EQUAL -1)
    message(FATAL_ERROR
      "Meson wrap consumer build did not pass expected depfile argument '${_expected_depfile_flag}'.\n"
      "mock stdout:\n${_mock_build_out}\n"
      "mock stderr:\n${_mock_build_err}\n"
      "suite stdout:\n${_build_out}\n"
      "suite stderr:\n${_build_err}")
  endif()
endforeach()

set(_header_manifest "${_meson_header_dir}/gentest_downstream_header.artifact_manifest.json")
file(READ "${_header_manifest}" _header_manifest_json)
foreach(_expected_manifest_token IN ITEMS
    "\"kind\": \"cxx-header-declaration-registration\""
    "\"role\": \"registration\""
    "\"compile_as\": \"cxx-header-declaration-registration\""
    "\"target_attachment\": \"append-generated-source\""
    "\"includes_authored_source\": false"
    "\"replaces_authored_source\": false"
    "\"scan_slot_kind\": \"authored-tu\""
    "\"requires_module_scan\": false")
  string(FIND "${_header_manifest_json}" "${_expected_manifest_token}" _manifest_token_pos)
  if(_manifest_token_pos EQUAL -1)
    message(FATAL_ERROR
      "Meson wrap consumer header artifact manifest is missing '${_expected_manifest_token}'.\n"
      "${_header_manifest_json}")
  endif()
endforeach()

set(_registration_source "${_meson_header_dir}/tu_0000_downstream_header_cases.header_registration.gentest.cpp")
file(READ "${_registration_source}" _registration_source_content)
string(FIND "${_registration_source_content}" "cases.cpp" _authored_include_pos)
if(NOT _authored_include_pos EQUAL -1)
  message(FATAL_ERROR "Additive Meson registration must not include the authored cases.cpp.\n${_registration_source_content}")
endif()

# A suite without an authored .cpp scans each declaration header on its own;
# the generated registration sources are then the suite's translation units.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}" compile -C "${_out_dir}" -v gentest_downstream_header_only
  WORKING_DIRECTORY "${_scratch_root}/workspace"
  RESULT_VARIABLE _header_only_build_rc
  OUTPUT_VARIABLE _header_only_build_out
  ERROR_VARIABLE _header_only_build_err)
if(NOT _header_only_build_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson wrap consumer header-only compile failed.\n"
    "stdout:\n${_header_only_build_out}\n"
    "stderr:\n${_header_only_build_err}")
endif()

foreach(_expected_file IN ITEMS
    "${_meson_header_dir}/tu_0000_downstream_header_only_header_only_cases.header_registration.gentest.cpp"
    "${_meson_header_dir}/gentest_downstream_header_only.artifact_manifest.json")
  if(NOT EXISTS "${_expected_file}")
    message(FATAL_ERROR
      "Meson wrap consumer header-only build did not produce expected artifact '${_expected_file}'.\n"
      "stdout:\n${_header_only_build_out}\n"
      "stderr:\n${_header_only_build_err}")
  endif()
endforeach()

set(_header_only_manifest "${_meson_header_dir}/gentest_downstream_header_only.artifact_manifest.json")
file(READ "${_header_only_manifest}" _header_only_manifest_json)
foreach(_expected_manifest_token IN ITEMS
    "\"kind\": \"cxx-header-declaration-registration\""
    "\"target_attachment\": \"append-generated-source\""
    "\"includes_authored_source\": false"
    "\"replaces_authored_source\": false"
    "\"scan_slot_kind\": \"fallback-header\""
    "\"requires_module_scan\": false")
  string(FIND "${_header_only_manifest_json}" "${_expected_manifest_token}" _header_only_manifest_token_pos)
  if(_header_only_manifest_token_pos EQUAL -1)
    message(FATAL_ERROR
      "Meson wrap consumer header-only artifact manifest is missing '${_expected_manifest_token}'.\n"
      "${_header_only_manifest_json}")
  endif()
endforeach()

set(_header_only_bin "${_meson_header_dir}/gentest_downstream_header_only")
if(NOT EXISTS "${_header_only_bin}")
  message(FATAL_ERROR "Expected built Meson header-only consumer binary was not found: ${_header_only_bin}")
endif()

execute_process(
  COMMAND "${_header_only_bin}" --list
  RESULT_VARIABLE _header_only_list_rc
  OUTPUT_VARIABLE _header_only_list_out
  ERROR_VARIABLE _header_only_list_err)
if(NOT _header_only_list_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson header-only consumer listing failed.\n"
    "stdout:\n${_header_only_list_out}\n"
    "stderr:\n${_header_only_list_err}")
endif()
foreach(_expected IN ITEMS
    "downstream/header_only/header_only_test"
    "downstream/header_only/header_only_second")
  string(FIND "${_header_only_list_out}" "${_expected}" _header_only_expected_pos)
  if(_header_only_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "Meson header-only consumer listing is missing '${_expected}'.\n"
      "stdout:\n${_header_only_list_out}")
  endif()
endforeach()

execute_process(
  COMMAND "${_header_only_bin}"
  RESULT_VARIABLE _header_only_run_rc
  OUTPUT_VARIABLE _header_only_run_out
  ERROR_VARIABLE _header_only_run_err)
if(NOT _header_only_run_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson header-only consumer run failed.\n"
    "stdout:\n${_header_only_run_out}\n"
    "stderr:\n${_header_only_run_err}")
endif()

# Require both verdicts from Meson's own test runner.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}" test -C "${_out_dir}"
          --verbose downstream_death_exit downstream_death_skip
  RESULT_VARIABLE _death_rc OUTPUT_VARIABLE _death_out ERROR_VARIABLE _death_err)
if(NOT _death_rc EQUAL 0 OR NOT _death_out MATCHES "Death test passed: downstream/death/exit"
   OR NOT _death_out MATCHES "downstream_death_skip[ ]+SKIP" OR NOT _death_out MATCHES "\\[ SKIP \\] downstream/death/skip")
  message(FATAL_ERROR "Unexpected Meson death test results.\n${_death_out}\n${_death_err}")
endif()

# Ensure a framework failure reaches Meson as a failing test.
execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}" test -C "${_out_dir}"
          --verbose --test-args=--repeat=2 downstream_death_exit
  RESULT_VARIABLE _invalid_rc OUTPUT_VARIABLE _invalid_out ERROR_VARIABLE _invalid_err)
if(_invalid_rc EQUAL 0 OR NOT "${_invalid_out}\n${_invalid_err}" MATCHES "Death test did not reach the selected test body")
  message(FATAL_ERROR "Meson did not reject the invalid death test invocation.\n${_invalid_out}\n${_invalid_err}")
endif()

set(_consumer_bin "${_meson_header_dir}/gentest_downstream_header")
if(NOT EXISTS "${_consumer_bin}")
  message(FATAL_ERROR "Expected built Meson wrap consumer binary was not found: ${_consumer_bin}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --list
  RESULT_VARIABLE _list_rc
  OUTPUT_VARIABLE _list_out
  ERROR_VARIABLE _list_err)
if(NOT _list_rc EQUAL 0)
  message(FATAL_ERROR
    "Meson wrap consumer listing failed.\n"
    "stdout:\n${_list_out}\n"
    "stderr:\n${_list_err}")
endif()

foreach(_expected IN ITEMS
    "downstream/header_test"
    "downstream/header_mock"
    "downstream/header_log_sink"
    "downstream/header_bench"
    "downstream/header_jitter")
  string(FIND "${_list_out}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "Meson wrap consumer listing is missing '${_expected}'.\n"
      "stdout:\n${_list_out}")
  endif()
endforeach()

execute_process(
  COMMAND "${_consumer_bin}" --run=downstream/header_test --kind=test
  RESULT_VARIABLE _test_rc
  OUTPUT_VARIABLE _test_out
  ERROR_VARIABLE _test_err)
if(NOT _test_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Meson wrap consumer test failed.\n"
    "stdout:\n${_test_out}\n"
    "stderr:\n${_test_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=downstream/header_mock --kind=test
  RESULT_VARIABLE _mock_rc
  OUTPUT_VARIABLE _mock_out
  ERROR_VARIABLE _mock_err)
if(NOT _mock_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Meson wrap consumer mock test failed.\n"
    "stdout:\n${_mock_out}\n"
    "stderr:\n${_mock_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=downstream/header_log_sink --kind=test
  RESULT_VARIABLE _log_sink_rc
  OUTPUT_VARIABLE _log_sink_out
  ERROR_VARIABLE _log_sink_err)
if(NOT _log_sink_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Meson wrap consumer log sink test failed.\n"
    "stdout:\n${_log_sink_out}\n"
    "stderr:\n${_log_sink_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=downstream/header_bench --kind=bench
  RESULT_VARIABLE _bench_rc
  OUTPUT_VARIABLE _bench_out
  ERROR_VARIABLE _bench_err)
if(NOT _bench_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Meson wrap consumer bench failed.\n"
    "stdout:\n${_bench_out}\n"
    "stderr:\n${_bench_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=downstream/header_jitter --kind=jitter
  RESULT_VARIABLE _jitter_rc
  OUTPUT_VARIABLE _jitter_out
  ERROR_VARIABLE _jitter_err)
if(NOT _jitter_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Meson wrap consumer jitter failed.\n"
    "stdout:\n${_jitter_out}\n"
    "stderr:\n${_jitter_err}")
endif()

# Only the multi-header suite should enable incremental discovery by default.
include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
set(_meson_command "${CMAKE_COMMAND}" -E env ${_meson_env} "${_meson}")
set(_compile ${_meson_command} compile -C "${_out_dir}" -v)
set(_cache_root "${_meson_header_dir}/downstream_header_only.gentest")
set(_cold "${_combined_build_log}\n${_header_only_build_out}\n${_header_only_build_err}")
string(REGEX MATCHALL "--incremental" _incremental_flags "${_cold}")
list(LENGTH _incremental_flags _incremental_count)
if(NOT _cold MATCHES "--discover-mocks" OR NOT _cold MATCHES "--scan-slot-kind authored-tu" OR
   NOT _incremental_count EQUAL 1 OR NOT _cold MATCHES "downstream_header_only[.]gentest[^\n]*--incremental")
  message(FATAL_ERROR "Only the multi-header suite should enable incremental discovery.\n${_cold}")
endif()
if(NOT _cold MATCHES "discovery miss for '[^']*header_only_cases[.]hpp'" OR
   NOT _cold MATCHES "discovery miss for '[^']*death_cases[.]hpp'" OR
   EXISTS "${_meson_header_dir}/.gentest-discovery")
  message(FATAL_ERROR "Expected a cold scan of both headers with no shared cache.\n${_cold}")
endif()

file(REMOVE "${_unrelated}")
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only OUTPUT_VARIABLE _noop)
if(_noop MATCHES "--tu-out-dir")
  message(FATAL_ERROR "Meson repeated discovery without an edit.\n${_noop}")
endif()

# An indirect edit must refresh discovery and remove the previous name.
if(NOT _header_only_list_out MATCHES "downstream/tracked_before")
  message(FATAL_ERROR "Missing initial case from the included header")
endif()
file(WRITE "${_tracked}" "#define TRACKED_CASE tracked_after\n")
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only)
gentest_check_run_or_fail(COMMAND "${_header_only_bin}" --list OUTPUT_VARIABLE _renamed)
if(NOT _renamed MATCHES "downstream/tracked_after" OR _renamed MATCHES "downstream/tracked_before")
  message(FATAL_ERROR "Stale registration after a transitive header edit: ${_renamed}")
endif()

file(APPEND "${_scratch_root}/workspace/tests/header_only_cases.hpp"
     "\nnamespace downstream { [[gentest::test]] inline void added_case() {} }\n")
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only OUTPUT_VARIABLE _edit)
if(NOT _edit MATCHES "discovery miss for '[^']*header_only_cases[.]hpp'" OR
   NOT _edit MATCHES "discovery hit for '[^']*death_cases[.]hpp'")
  message(FATAL_ERROR "Expected reuse of only the unchanged header.\n${_edit}")
endif()
gentest_check_run_or_fail(COMMAND "${_header_only_bin}" --list OUTPUT_VARIABLE _updated)
if(NOT _updated MATCHES "downstream/added_case" OR NOT _updated MATCHES "downstream/death/exit")
  message(FATAL_ERROR "Meson lost a new or cached case.\n${_updated}")
endif()

# Remove the first scan slot, then restore it after the other header.
file(READ "${_scratch_root}/workspace/meson.build" _original)
set(_pair "'tests/header_only_cases.hpp', 'tests/death_cases.hpp'")
string(REPLACE "${_pair}" "'tests/death_cases.hpp'" _reduced "${_original}")
file(WRITE "${_scratch_root}/workspace/meson.build" "${_reduced}")
file(RENAME "${_scratch_root}/workspace/tests/header_only_cases.hpp" "${_scratch_root}/saved.hpp")
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only)
gentest_check_run_or_fail(COMMAND "${_header_only_bin}" --list OUTPUT_VARIABLE _reduced_list)
if(_reduced_list MATCHES "downstream/(added_case|header_only/|tracked_after)" OR NOT _reduced_list MATCHES "downstream/death/exit")
  message(FATAL_ERROR "Unexpected inventory after removing the first header: ${_reduced_list}")
endif()

file(RENAME "${_scratch_root}/saved.hpp" "${_scratch_root}/workspace/tests/header_only_cases.hpp")
string(REPLACE "${_pair}" "'tests/death_cases.hpp', 'tests/header_only_cases.hpp'" _restored "${_original}")
file(WRITE "${_scratch_root}/workspace/meson.build" "${_restored}")
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only)
gentest_check_run_or_fail(COMMAND "${_header_only_bin}" --list OUTPUT_VARIABLE _restored_list)
if(NOT _restored_list STREQUAL _updated)
  message(FATAL_ERROR "Restoring the header changed the test inventory: ${_restored_list}")
endif()

# Rename the definitions and public header to the same stem in a live build.
set(_workspace "${_scratch_root}/workspace")
file(RENAME "${_workspace}/tests/header_mock_defs.hpp" "${_workspace}/tests/ledger.hpp")
foreach(_file IN ITEMS meson.build tests/cases.cpp)
  file(READ "${_workspace}/${_file}" _contents)
  string(REPLACE "header_mock_defs.hpp" "ledger.hpp" _contents "${_contents}")
  string(REPLACE "gentest_downstream_mocks.hpp" "ledger.h" _contents "${_contents}")
  file(WRITE "${_workspace}/${_file}" "${_contents}")
endforeach()
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header)
execute_process(COMMAND "${_consumer_bin}" --list OUTPUT_VARIABLE _after_rename COMMAND_ERROR_IS_FATAL ANY)
if(NOT EXISTS "${_meson_header_dir}/ledger.h" OR EXISTS "${_meson_header_dir}/header_mock_defs.h"
   OR NOT _after_rename STREQUAL _list_out)
  message(FATAL_ERROR "Renaming mock definitions left stale headers or changed test registration: ${_after_rename}")
endif()

# Reconfigure through the original entry point and verify its output path.
gentest_check_run_or_fail(COMMAND ${_meson_command} configure "${_out_dir}" -Dlegacy=true)
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only)
gentest_check_run_or_fail(COMMAND "${_header_only_bin}" --list OUTPUT_VARIABLE _legacy_list)
if(NOT _legacy_list STREQUAL _updated)
  message(FATAL_ERROR "The legacy Meson entry point changed the registered cases.")
endif()

# Disabling reuse must leave the previous snapshots covered by normal clean.
gentest_check_run_or_fail(COMMAND ${_meson_command} configure "${_out_dir}" -Dincremental=false)
gentest_check_run_or_fail(COMMAND ${_compile} gentest_downstream_header_only OUTPUT_VARIABLE _disabled)
if(NOT _disabled MATCHES "--tu-out-dir" OR _disabled MATCHES "--incremental")
  message(FATAL_ERROR "Expected normal discovery after disabling reuse.\n${_disabled}")
endif()
gentest_check_run_or_fail(COMMAND ${_compile} --clean)
if(EXISTS "${_meson_header_dir}/downstream_header_mocks.gentest.h")
  message(FATAL_ERROR "Meson clean left the private mock header behind.")
endif()
if(EXISTS "${_cache_root}")
  message(FATAL_ERROR "Meson clean left the suite discovery directory behind.")
endif()
