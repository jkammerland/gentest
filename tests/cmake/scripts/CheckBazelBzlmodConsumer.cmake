if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckBazelBzlmodConsumer.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT)
  message(FATAL_ERROR "CheckBazelBzlmodConsumer.cmake: BUILD_ROOT not set")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/BazelConsumerSupport.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/ModuleArtifactManifestAssertions.cmake")

if(DEFINED BAZEL_EXECUTABLE AND NOT BAZEL_EXECUTABLE STREQUAL "")
  if(NOT EXISTS "${BAZEL_EXECUTABLE}")
    message(FATAL_ERROR "BAZEL_EXECUTABLE points to a missing bazel/bazelisk executable: ${BAZEL_EXECUTABLE}")
  endif()
  set(_bazel "${BAZEL_EXECUTABLE}")
elseif(NOT "$ENV{BAZEL_EXECUTABLE}" STREQUAL "")
  if(NOT EXISTS "$ENV{BAZEL_EXECUTABLE}")
    message(FATAL_ERROR "BAZEL_EXECUTABLE points to a missing bazel/bazelisk executable: $ENV{BAZEL_EXECUTABLE}")
  endif()
  set(_bazel "$ENV{BAZEL_EXECUTABLE}")
else()
  find_program(_bazel NAMES bazelisk bazel bazelisk.exe bazel.exe bazelisk.cmd bazel.cmd bazelisk.bat bazel.bat)
endif()
if(NOT _bazel)
  message(STATUS "GENTEST_SKIP_TEST: bazel/bazelisk not found; skipping Bazel Bzlmod consumer check.")
  return()
endif()
if(WIN32 AND NOT GENTEST_BAZEL_HELPER_CONTRACT)
  message(STATUS
    "GENTEST_SKIP_TEST: Skipping the Bazel Bzlmod consumer execution check on Windows: the automatic local exec-tool fallback is disabled; "
    "Windows consumers must register a packaged Gentest/Clang toolchain with its DLL closure.")
  return()
endif()

set(_bazel_command "${_bazel}")
if(WIN32 AND _bazel MATCHES "\\.(cmd|bat)$")
  file(TO_NATIVE_PATH "${_bazel}" _bazel_native)
  set(_bazel_command cmd /d /c call "${_bazel_native}")
endif()

function(_gentest_resolve_bazel_binary_path base_path out_var)
  set(_candidates "${base_path}")
  if(WIN32)
    list(APPEND _candidates "${base_path}.exe" "${base_path}.cmd" "${base_path}.bat")
  endif()
  foreach(_candidate IN LISTS _candidates)
    if(EXISTS "${_candidate}")
      set(${out_var} "${_candidate}" PARENT_SCOPE)
      return()
    endif()
  endforeach()
  set(${out_var} "" PARENT_SCOPE)
endfunction()

function(_gentest_resolve_llvm_cmake_dirs clang_cxx out_llvm_dir out_clang_dir)
  get_filename_component(_clang_real "${clang_cxx}" REALPATH)
  get_filename_component(_clang_bin_dir "${_clang_real}" DIRECTORY)
  get_filename_component(_clang_prefix "${_clang_bin_dir}/.." ABSOLUTE)

  set(_llvm_candidates
    "${_clang_prefix}/lib/cmake/llvm"
    "${_clang_prefix}/lib64/cmake/llvm"
    /opt/homebrew/opt/llvm/lib/cmake/llvm
    /usr/local/opt/llvm/lib/cmake/llvm
    /usr/lib64/llvm23/lib64/cmake/llvm
    /usr/lib64/llvm22/lib64/cmake/llvm
    /usr/lib64/llvm21/lib64/cmake/llvm
    /usr/lib64/llvm20/lib64/cmake/llvm
    /usr/lib/llvm-23/lib/cmake/llvm
    /usr/lib/llvm-22/lib/cmake/llvm
    /usr/lib/llvm-21/lib/cmake/llvm
    /usr/lib/llvm-20/lib/cmake/llvm)
  set(_clang_candidates
    "${_clang_prefix}/lib/cmake/clang"
    "${_clang_prefix}/lib64/cmake/clang"
    /opt/homebrew/opt/llvm/lib/cmake/clang
    /usr/local/opt/llvm/lib/cmake/clang
    /usr/lib64/llvm23/lib64/cmake/clang
    /usr/lib64/llvm22/lib64/cmake/clang
    /usr/lib64/llvm21/lib64/cmake/clang
    /usr/lib64/llvm20/lib64/cmake/clang
    /usr/lib/llvm-23/lib/cmake/clang
    /usr/lib/llvm-22/lib/cmake/clang
    /usr/lib/llvm-21/lib/cmake/clang
    /usr/lib/llvm-20/lib/cmake/clang)

  set(_resolved_llvm "")
  if(DEFINED LLVM_DIR AND NOT LLVM_DIR STREQUAL "" AND EXISTS "${LLVM_DIR}/LLVMConfig.cmake")
    set(_resolved_llvm "${LLVM_DIR}")
  endif()
  if(_resolved_llvm STREQUAL "" AND NOT "$ENV{LLVM_DIR}" STREQUAL "" AND EXISTS "$ENV{LLVM_DIR}/LLVMConfig.cmake")
    set(_resolved_llvm "$ENV{LLVM_DIR}")
  endif()
  foreach(_candidate IN LISTS _llvm_candidates)
    if(_resolved_llvm STREQUAL "" AND EXISTS "${_candidate}/LLVMConfig.cmake")
      set(_resolved_llvm "${_candidate}")
      break()
    endif()
  endforeach()

  set(_resolved_clang "")
  if(DEFINED Clang_DIR AND NOT Clang_DIR STREQUAL "" AND EXISTS "${Clang_DIR}/ClangConfig.cmake")
    set(_resolved_clang "${Clang_DIR}")
  endif()
  if(_resolved_clang STREQUAL "" AND NOT "$ENV{Clang_DIR}" STREQUAL "" AND EXISTS "$ENV{Clang_DIR}/ClangConfig.cmake")
    set(_resolved_clang "$ENV{Clang_DIR}")
  endif()
  if(_resolved_clang STREQUAL "" AND NOT _resolved_llvm STREQUAL "")
    get_filename_component(_llvm_cmake_parent "${_resolved_llvm}" DIRECTORY)
    set(_clang_from_llvm "${_llvm_cmake_parent}/clang")
    if(EXISTS "${_clang_from_llvm}/ClangConfig.cmake")
      set(_resolved_clang "${_clang_from_llvm}")
    endif()
  endif()
  foreach(_candidate IN LISTS _clang_candidates)
    if(_resolved_clang STREQUAL "" AND EXISTS "${_candidate}/ClangConfig.cmake")
      set(_resolved_clang "${_candidate}")
      break()
    endif()
  endforeach()

  set(${out_llvm_dir} "${_resolved_llvm}" PARENT_SCOPE)
  set(${out_clang_dir} "${_resolved_clang}" PARENT_SCOPE)
endfunction()

set(_gentest_clang_search_paths
  $ENV{LLVM_BIN}
  /opt/homebrew/opt/llvm@23/bin
  /opt/homebrew/opt/llvm@22/bin
  /opt/homebrew/opt/llvm@21/bin
  /opt/homebrew/opt/llvm@20/bin
  /usr/local/opt/llvm@23/bin
  /usr/local/opt/llvm@22/bin
  /usr/local/opt/llvm@21/bin
  /usr/local/opt/llvm@20/bin
  /opt/homebrew/opt/llvm/bin
  /usr/local/opt/llvm/bin
  /opt/homebrew/bin
  /usr/local/bin
  /usr/lib64/llvm23/bin
  /usr/lib64/llvm22/bin
  /usr/lib64/llvm21/bin
  /usr/lib64/llvm20/bin
  /usr/lib/llvm-23/bin
  /usr/lib/llvm-22/bin
  /usr/lib/llvm-21/bin
  /usr/lib/llvm-20/bin
  /usr/bin)

function(_gentest_filter_non_ccache_paths out_var)
  set(_filtered_paths "")
  foreach(_path IN LISTS ARGN)
    if("${_path}" STREQUAL "")
      continue()
    endif()
    if(_path MATCHES "(^|[/\\\\])ccache([/\\\\]|$)")
      continue()
    endif()
    list(APPEND _filtered_paths "${_path}")
  endforeach()
  list(REMOVE_DUPLICATES _filtered_paths)
  set(${out_var} "${_filtered_paths}" PARENT_SCOPE)
endfunction()

function(_gentest_resolve_non_ccache_clang candidate out_var)
  set(_resolved "${candidate}")
  if(NOT "${candidate}" STREQUAL "" AND EXISTS "${candidate}" AND candidate MATCHES "(^|[/\\\\])ccache([/\\\\]|$)")
    get_filename_component(_candidate_real "${candidate}" REALPATH)
    get_filename_component(_candidate_real_name "${_candidate_real}" NAME)
    if(EXISTS "${_candidate_real}" AND NOT _candidate_real_name MATCHES "^ccache(\\.exe)?$")
      set(_resolved "${_candidate_real}")
    else()
      set(_gentest_non_ccache_clang_search_paths "")
      if(NOT "$ENV{PATH}" STREQUAL "")
        cmake_path(CONVERT "$ENV{PATH}" TO_CMAKE_PATH_LIST _gentest_env_path_entries NORMALIZE)
        _gentest_filter_non_ccache_paths(_gentest_env_non_ccache_clang_search_paths ${_gentest_env_path_entries})
        list(APPEND _gentest_non_ccache_clang_search_paths ${_gentest_env_non_ccache_clang_search_paths})
      endif()
      _gentest_filter_non_ccache_paths(_gentest_known_non_ccache_clang_search_paths ${_gentest_clang_search_paths})
      list(APPEND _gentest_non_ccache_clang_search_paths ${_gentest_known_non_ccache_clang_search_paths})
      list(REMOVE_DUPLICATES _gentest_non_ccache_clang_search_paths)
      set(_gentest_search_names "")
      foreach(_gentest_name IN LISTS ARGN)
        if(_gentest_name STREQUAL "clang++" OR _gentest_name STREQUAL "clang")
          list(APPEND _gentest_search_names "${_gentest_name}")
        endif()
      endforeach()
      list(APPEND _gentest_search_names ${ARGN})
      list(REMOVE_DUPLICATES _gentest_search_names)
      unset(_resolved_candidate CACHE)
      unset(_resolved_candidate)
      find_program(_resolved_candidate
        NAMES ${_gentest_search_names}
        PATHS ${_gentest_non_ccache_clang_search_paths}
        NO_DEFAULT_PATH
        NO_CACHE)
      if(_resolved_candidate)
        set(_resolved "${_resolved_candidate}")
      endif()
    endif()
  endif()
  set(${out_var} "${_resolved}" PARENT_SCOPE)
endfunction()

set(_resource_dir "")
set(_use_explicit_c_compiler FALSE)
set(_codegen_host_clang "")
if(DEFINED CXX_COMPILER AND NOT CXX_COMPILER STREQUAL "")
  if(NOT EXISTS "${CXX_COMPILER}")
    message(FATAL_ERROR "CXX_COMPILER points to a missing clang++ executable: ${CXX_COMPILER}")
  endif()
  _gentest_resolve_non_ccache_clang("${CXX_COMPILER}" _configured_cxx clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
  execute_process(
    COMMAND "${_configured_cxx}" -print-resource-dir
    RESULT_VARIABLE _configured_resource_rc
    OUTPUT_VARIABLE _configured_resource_out
    ERROR_VARIABLE _configured_resource_err
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(_configured_resource_rc EQUAL 0 AND NOT _configured_resource_out STREQUAL "")
    set(_codegen_host_clang "${_configured_cxx}")
    set(_resource_dir "${_configured_resource_out}")
    set(_use_explicit_c_compiler TRUE)
  endif()
endif()
if(_codegen_host_clang STREQUAL "" AND NOT "$ENV{GENTEST_BAZEL_LOCAL_CLANG}" STREQUAL "")
  set(_codegen_host_clang "$ENV{GENTEST_BAZEL_LOCAL_CLANG}")
  if(NOT EXISTS "${_codegen_host_clang}")
    message(FATAL_ERROR "GENTEST_BAZEL_LOCAL_CLANG points to a missing clang++ executable: ${_codegen_host_clang}")
  endif()
  _gentest_resolve_non_ccache_clang("${_codegen_host_clang}" _codegen_host_clang clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
endif()
if(_codegen_host_clang STREQUAL "")
  if(NOT "$ENV{LLVM_BIN}" STREQUAL "" AND EXISTS "$ENV{LLVM_BIN}/clang++")
    set(_codegen_host_clang "$ENV{LLVM_BIN}/clang++")
  endif()
endif()
if(_codegen_host_clang STREQUAL "")
  find_program(_codegen_host_clang NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++
    PATHS ${_gentest_clang_search_paths}
    NO_DEFAULT_PATH)
endif()
if(NOT _codegen_host_clang)
  find_program(_codegen_host_clang NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
endif()
if(NOT _codegen_host_clang)
  message(STATUS "GENTEST_SKIP_TEST: clang++ not found; skipping Bazel Bzlmod consumer check.")
  return()
endif()
_gentest_resolve_non_ccache_clang("${_codegen_host_clang}" _codegen_host_clang clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
gentest_skip_unsupported_bazel_consumer("${_codegen_host_clang}")
if(GENTEST_BAZEL_CONSUMER_UNSUPPORTED)
  return()
endif()

get_filename_component(_clang_bin_dir "${_codegen_host_clang}" DIRECTORY)
if(_use_explicit_c_compiler AND DEFINED C_COMPILER AND NOT C_COMPILER STREQUAL "")
  if(NOT EXISTS "${C_COMPILER}")
    message(FATAL_ERROR "C_COMPILER points to a missing clang executable: ${C_COMPILER}")
  endif()
  _gentest_resolve_non_ccache_clang("${C_COMPILER}" _clang_cc clang-23 clang-22 clang-21 clang-20 clang-19 clang)
else()
  find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang
    PATHS "${_clang_bin_dir}" ${_gentest_clang_search_paths}
    NO_DEFAULT_PATH)
  if(NOT _clang_cc)
    find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang
      PATHS ${_gentest_clang_search_paths})
  endif()
endif()
if(NOT _clang_cc)
  message(FATAL_ERROR "Failed to locate clang adjacent to ${_codegen_host_clang}")
endif()
_gentest_resolve_non_ccache_clang("${_clang_cc}" _clang_cc clang-23 clang-22 clang-21 clang-20 clang-19 clang)

if(_resource_dir STREQUAL "")
  execute_process(
    COMMAND "${_codegen_host_clang}" -print-resource-dir
    RESULT_VARIABLE _resource_rc
    OUTPUT_VARIABLE _resource_out
    ERROR_VARIABLE _resource_err
    OUTPUT_STRIP_TRAILING_WHITESPACE)
  if(NOT _resource_rc EQUAL 0 OR _resource_out STREQUAL "")
    message(FATAL_ERROR "Failed to query clang resource dir.\nstdout:\n${_resource_out}\nstderr:\n${_resource_err}")
  endif()
  set(_resource_dir "${_resource_out}")
endif()

_gentest_resolve_llvm_cmake_dirs("${_codegen_host_clang}" _llvm_dir _clang_dir)
if(_llvm_dir STREQUAL "" OR _clang_dir STREQUAL "")
  message(FATAL_ERROR
    "Failed to locate LLVM/Clang CMake package directories for the Bazel Bzlmod consumer check.\n"
    "host clang: ${_codegen_host_clang}\nLLVM_DIR: ${_llvm_dir}\nClang_DIR: ${_clang_dir}")
endif()

set(_path_sep ":")
if(WIN32)
  set(_path_sep ";")
endif()
set(_tool_path "${_clang_bin_dir}${_path_sep}$ENV{PATH}")

if(WIN32)
  set(_fixture_dir "${BUILD_ROOT}/bzc")
  set(_workspace_dir "${_fixture_dir}/w")
  set(_output_root "${_fixture_dir}/o")
  set(_repo_cache "${_fixture_dir}/r")
else()
  set(_fixture_dir "${BUILD_ROOT}/bazel_bzlmod_consumer")
  set(_workspace_dir "${_fixture_dir}/workspace")
  set(_output_root "${_fixture_dir}/output")
  set(_repo_cache "${_fixture_dir}/repo-cache")
endif()
file(REMOVE_RECURSE "${_fixture_dir}")
file(MAKE_DIRECTORY "${_workspace_dir}")
file(COPY "${SOURCE_DIR}/tests/downstream/bazel_bzlmod_consumer/" DESTINATION "${_workspace_dir}")
file(WRITE "${_workspace_dir}/tests/unrelated.hpp" "#pragma once\n")

# Give the dependency the same mock package at a path the main repository
# lacks, so only the dependency's own root can resolve it.
file(GLOB _clock_files RELATIVE "${_workspace_dir}/clock" "${_workspace_dir}/clock/*")
foreach(_clock_file IN LISTS _clock_files)
  file(READ "${_workspace_dir}/clock/${_clock_file}" _clock_text)
  string(REPLACE "clock/" "gauge/" _clock_text "${_clock_text}")
  file(WRITE "${_workspace_dir}/widget_checks/gauge/${_clock_file}" "${_clock_text}")
endforeach()
set(GENTEST_SOURCE_DIR "${SOURCE_DIR}")
configure_file(
  "${SOURCE_DIR}/tests/downstream/bazel_bzlmod_consumer/MODULE.bazel.in"
  "${_workspace_dir}/MODULE.bazel"
  @ONLY)
file(MAKE_DIRECTORY "${_output_root}")
file(MAKE_DIRECTORY "${_repo_cache}")

set(_bazel_env
  "CCACHE_DISABLE=1"
  "PATH=${_tool_path}"
  "CC=${_clang_cc}"
  "CXX=${_codegen_host_clang}"
  "LLVM_BIN=${_clang_bin_dir}"
  "LLVM_DIR=${_llvm_dir}"
  "Clang_DIR=${_clang_dir}"
  "GENTEST_BAZEL_LOCAL_CLANG=${_codegen_host_clang}"
  "GENTEST_BAZEL_LOCAL_SDKROOT=$ENV{SDKROOT}"
  "HOME=$ENV{HOME}")

set(_build_args
  --output_user_root=${_output_root}
  build
  --repo_contents_cache=${_repo_cache}
  --experimental_cpp_modules
  --action_env=CCACHE_DISABLE
  --action_env=PATH
  --action_env=CC
  --action_env=CXX
  --action_env=LLVM_BIN
  --action_env=LLVM_DIR
  --action_env=Clang_DIR
  --host_action_env=CCACHE_DISABLE
  --host_action_env=PATH
  --host_action_env=CC
  --host_action_env=CXX
  --host_action_env=LLVM_BIN
  --host_action_env=LLVM_DIR
  --host_action_env=Clang_DIR
  --host_action_env=HOME
  --repo_env=PATH
  --repo_env=CC
  --repo_env=CXX
  --repo_env=LLVM_BIN
  --repo_env=LLVM_DIR
  --repo_env=Clang_DIR
  --repo_env=GENTEST_BAZEL_LOCAL_CLANG
  --repo_env=GENTEST_BAZEL_LOCAL_SDKROOT
  --repo_env=HOME
  //:gentest_downstream_header_mocks
  //:gentest_downstream_header
  //:gentest_downstream_module_mocks
  //:gentest_downstream_module)

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env}
          ${_bazel_command}
          ${_build_args}
  WORKING_DIRECTORY "${_workspace_dir}"
  RESULT_VARIABLE _build_rc
  OUTPUT_VARIABLE _build_out
  ERROR_VARIABLE _build_err)
if(NOT _build_rc EQUAL 0)
  message(FATAL_ERROR
    "Bazel Bzlmod downstream build failed.\n"
    "workspace: ${_workspace_dir}\n"
    "stdout:\n${_build_out}\n"
    "stderr:\n${_build_err}")
endif()

if(NOT GENTEST_BAZEL_HELPER_CONTRACT)
  set(_check_args ${_build_args})
  list(REMOVE_ITEM _check_args
    //:gentest_downstream_header_mocks
    //:gentest_downstream_header
    //:gentest_downstream_module_mocks
    //:gentest_downstream_module)
  # Each external suite should run its conditional failure. Losing the package
  # include root silently produces a passing one-case suite instead.
  set(_run_args ${_check_args})
  list(TRANSFORM _run_args REPLACE "^build$" "run")
  foreach(_suite IN ITEMS
      @widget_checks//network:headers
      @widget_checks//network:generated_headers
      @widget_checks//network:modules)
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env} ${_bazel_command}
              ${_run_args} "${_suite}" -- --no-color
      WORKING_DIRECTORY "${_workspace_dir}"
      RESULT_VARIABLE _rc OUTPUT_VARIABLE _stdout ERROR_VARIABLE _stderr)
    set(_log "${_stdout}\n${_stderr}")
    if(NOT _rc STREQUAL "1" OR NOT _log MATCHES "\\[ FAIL \\] widget/optional"
       OR NOT _log MATCHES "lhs=4, rhs=5" OR NOT _log MATCHES "passed 1/2; failed 1")
      message(FATAL_ERROR "${_suite} did not execute the conditional failure (exit ${_rc}).\n${_log}")
    endif()
  endforeach()

  # The macros must load in projects that turn off Bazel's deprecated label APIs.
  set(_query_args --output_user_root=${_output_root} query --repo_contents_cache=${_repo_cache})
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env} ${_bazel_command} ${_query_args}
            --noincompatible_enable_deprecated_label_apis "//clock:all + @widget_checks//gauge:all"
    WORKING_DIRECTORY "${_workspace_dir}"
    RESULT_VARIABLE _query_rc OUTPUT_VARIABLE _query_out ERROR_VARIABLE _query_err)
  if(NOT _query_rc EQUAL 0 OR NOT _query_out MATCHES "//clock:suite" OR NOT _query_out MATCHES "//gauge:suite")
    message(FATAL_ERROR "The macros did not load without deprecated label APIs.\n${_query_out}\n${_query_err}")
  endif()

  foreach(_suite IN ITEMS //clock:suite @widget_checks//gauge:suite)
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env} ${_bazel_command}
              ${_run_args} "${_suite}" -- --no-color
      WORKING_DIRECTORY "${_workspace_dir}"
      RESULT_VARIABLE _rc OUTPUT_VARIABLE _stdout ERROR_VARIABLE _stderr)
    set(_log "${_stdout}\n${_stderr}")
    if(NOT _rc EQUAL 0 OR NOT _log MATCHES "passed 1/1; failed 0")
      message(FATAL_ERROR "${_suite} did not build and pass (exit ${_rc}).\n${_log}")
    endif()
  endforeach()

  set(_death_args ${_check_args})
  list(TRANSFORM _death_args REPLACE "^build$" "test")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env} ${_bazel_command} ${_death_args}
            --test_output=all //:downstream_death_exit //:downstream_death_skip
    WORKING_DIRECTORY "${_workspace_dir}"
    RESULT_VARIABLE _death_rc OUTPUT_VARIABLE _death_out ERROR_VARIABLE _death_err)
  set(_death_output "${_death_out}\n${_death_err}")
  if(NOT _death_rc EQUAL 0 OR NOT _death_output MATCHES "Death test passed: downstream/death/exit"
     OR NOT _death_output MATCHES "\\[ SKIP \\] downstream/death/skip")
    message(FATAL_ERROR "Unexpected Bazel death test results.\n${_death_out}\n${_death_err}")
  endif()

  # Bazel forwards test_arg to the child after the supervisor's own arguments.
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env} ${_bazel_command} ${_death_args}
            --test_output=all --test_arg=--repeat=2 //:downstream_death_exit
    WORKING_DIRECTORY "${_workspace_dir}"
    RESULT_VARIABLE _invalid_death_rc OUTPUT_VARIABLE _invalid_death_out ERROR_VARIABLE _invalid_death_err)
  if(_invalid_death_rc EQUAL 0 OR NOT "${_invalid_death_out}\n${_invalid_death_err}" MATCHES "Death test did not reach the selected test body")
    message(FATAL_ERROR "Bazel did not reject the invalid death test invocation.\n${_invalid_death_out}\n${_invalid_death_err}")
  endif()

  set(_invalid_source_hdr_args ${_check_args} //invalid_source_hdrs:bad)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env}
            ${_bazel_command}
            ${_invalid_source_hdr_args}
    WORKING_DIRECTORY "${_workspace_dir}"
    RESULT_VARIABLE _invalid_source_hdr_rc
    OUTPUT_VARIABLE _invalid_source_hdr_out
    ERROR_VARIABLE _invalid_source_hdr_err)
  if(_invalid_source_hdr_rc EQUAL 0)
    message(FATAL_ERROR "A cross-package source_hdrs label unexpectedly passed Bazel analysis.")
  endif()
  set(_invalid_source_hdr_log "${_invalid_source_hdr_out}\n${_invalid_source_hdr_err}")
  foreach(_required_source_hdr_diagnostic IN ITEMS
      "source_hdrs accepts same-package file paths only"
      "move '//:tests/private_case_value.hpp' to deps")
    string(FIND "${_invalid_source_hdr_log}" "${_required_source_hdr_diagnostic}" _source_hdr_diagnostic_pos)
    if(_source_hdr_diagnostic_pos EQUAL -1)
      message(FATAL_ERROR
        "Cross-package source_hdrs failure omitted '${_required_source_hdr_diagnostic}'.\n${_invalid_source_hdr_log}")
    endif()
  endforeach()
endif()

function(_gentest_assert_codegen_header_invalidation header label)
  set(_expected_mnemonics ${ARGN})
  file(APPEND "${header}" "\n// ${label} invalidation\n")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env}
            ${_bazel_command}
            ${_build_args}
            --subcommands
    WORKING_DIRECTORY "${_workspace_dir}"
    RESULT_VARIABLE _incremental_rc
    OUTPUT_VARIABLE _incremental_out
    ERROR_VARIABLE _incremental_err)
  if(NOT _incremental_rc EQUAL 0)
    message(FATAL_ERROR
      "Bazel Bzlmod build failed after ${label} changed.\n"
      "stdout:\n${_incremental_out}\nstderr:\n${_incremental_err}")
  endif()
  set(_incremental_log "${_incremental_out}\n${_incremental_err}")
  foreach(_mnemonic IN ITEMS GentestTextualMocksCodegen GentestTextualSuiteCodegen GentestModuleMocksCodegen GentestModuleSuiteCodegen)
    string(FIND "${_incremental_log}" "${_mnemonic}" _mnemonic_pos)
    list(FIND _expected_mnemonics "${_mnemonic}" _expected_index)
    if(_expected_index EQUAL -1)
      if(NOT _mnemonic_pos EQUAL -1)
        message(FATAL_ERROR "Changing ${label} unexpectedly reran ${_mnemonic}.\n${_incremental_log}")
      endif()
    elseif(_mnemonic_pos EQUAL -1)
      message(FATAL_ERROR
        "Changing ${label} did not rerun ${_mnemonic}; the header is missing from the action key.\n"
        "${_incremental_log}")
    endif()
  endforeach()
endfunction()

if(NOT GENTEST_BAZEL_HELPER_CONTRACT)
  _gentest_assert_codegen_header_invalidation(
    "${_workspace_dir}/tests/private_case_value.hpp"
    "an explicit source_hdrs header" GentestTextualSuiteCodegen GentestModuleSuiteCodegen)
  _gentest_assert_codegen_header_invalidation(
    "${_workspace_dir}/tests/dep_case_value.hpp"
    "a transitive CcInfo dependency header" GentestTextualSuiteCodegen GentestModuleSuiteCodegen)
  _gentest_assert_codegen_header_invalidation(
    "${_workspace_dir}/tests/service.hpp"
    "a mock support header" GentestTextualMocksCodegen GentestTextualSuiteCodegen)
  _gentest_assert_codegen_header_invalidation(
    "${_workspace_dir}/tests/unrelated.hpp" "an unrelated header")
  _gentest_assert_codegen_header_invalidation(
    "${_workspace_dir}/tests/mock_codegen_dep/mock_dep.hpp"
    "a cross-package mock-only CcInfo dependency header"
    GentestTextualMocksCodegen
    GentestTextualSuiteCodegen
    GentestModuleMocksCodegen
    GentestModuleSuiteCodegen)
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_bazel_env}
          ${_bazel_command}
          --output_user_root=${_output_root}
          info
          bazel-bin
  WORKING_DIRECTORY "${_workspace_dir}"
  RESULT_VARIABLE _bazel_bin_rc
  OUTPUT_VARIABLE _bazel_bin_out
  ERROR_VARIABLE _bazel_bin_err
  OUTPUT_STRIP_TRAILING_WHITESPACE)
if(NOT _bazel_bin_rc EQUAL 0 OR _bazel_bin_out STREQUAL "")
  message(FATAL_ERROR
    "Failed to resolve bazel-bin for the Bazel Bzlmod consumer check.\n"
    "stdout:\n${_bazel_bin_out}\n"
    "stderr:\n${_bazel_bin_err}")
endif()
file(TO_CMAKE_PATH "${_bazel_bin_out}" _bazel_bin_dir)

foreach(_expected_file IN ITEMS
    "${_bazel_bin_dir}/gen/gentest_downstream_header_mocks/api/gentest_downstream_mocks.hpp"
    "${_bazel_bin_dir}/gen/gentest_downstream_header_mocks/gentest_downstream_header_mocks_mock_registry.hpp"
    "${_bazel_bin_dir}/gen/gentest_downstream_header_mocks/gentest_downstream_header_mocks_mock_impl.hpp"
    "${_bazel_bin_dir}/gen/gentest_downstream_module_mocks/downstream/bazel/consumer_mocks.cppm"
    "${_bazel_bin_dir}/gen/gentest_downstream_module_mocks/gentest_downstream_module_mocks_mock_registry.hpp"
    "${_bazel_bin_dir}/gen/gentest_downstream_module_mocks/gentest_downstream_module_mocks_mock_impl.hpp"
    "${_bazel_bin_dir}/gen/gentest_downstream_module/tu_0000_cases.registration.gentest.cpp"
    "${_bazel_bin_dir}/gen/gentest_downstream_module/tu_0000_cases.gentest.h"
    "${_bazel_bin_dir}/gen/gentest_downstream_module/gentest_downstream_module.artifact_manifest.json")
  if(NOT EXISTS "${_expected_file}")
    message(FATAL_ERROR
      "Bazel Bzlmod consumer build did not produce expected artifact '${_expected_file}'.\n"
      "stdout:\n${_build_out}\n"
      "stderr:\n${_build_err}")
  endif()
endforeach()

gentest_expect_module_artifact_manifest(
  "${_bazel_bin_dir}/gen/gentest_downstream_module/gentest_downstream_module.artifact_manifest.json"
  "downstream.bazel.consumer_cases"
  "gentest_downstream_module:tests/cases.cppm"
  "tests/cases.cppm"
  "gentest_downstream_module/tu_0000_cases.registration.gentest.cpp")

foreach(_binary IN ITEMS
    "${_bazel_bin_dir}/gentest_downstream_header"
    "${_bazel_bin_dir}/gentest_downstream_module")
  set(_binary_base "${_binary}")
  _gentest_resolve_bazel_binary_path("${_binary_base}" _binary)
  if(_binary STREQUAL "")
    message(FATAL_ERROR "Expected Bazel downstream binary not found: ${_binary_base}")
  endif()

  execute_process(
    COMMAND "${_binary}" --list
    WORKING_DIRECTORY "${_workspace_dir}"
    RESULT_VARIABLE _list_rc
    OUTPUT_VARIABLE _list_out
    ERROR_VARIABLE _list_err)
  if(NOT _list_rc EQUAL 0)
    message(FATAL_ERROR
      "Running ${_binary} --list failed.\n"
      "stdout:\n${_list_out}\n"
      "stderr:\n${_list_err}")
  endif()

  foreach(_expected IN ITEMS
      "downstream/bazel/test"
      "downstream/bazel/mock"
      "downstream/bazel/log_sink"
      "downstream/bazel/bench"
      "downstream/bazel/jitter")
    string(FIND "${_list_out}" "${_expected}" _expected_pos)
    if(_expected_pos EQUAL -1)
      message(FATAL_ERROR
        "The downstream Bazel listing for ${_binary} is missing '${_expected}'.\n"
        "stdout:\n${_list_out}")
    endif()
  endforeach()

  foreach(_kind IN ITEMS "test" "bench" "jitter")
    if(_kind STREQUAL "test")
      set(_case_names "downstream/bazel/test;downstream/bazel/mock;downstream/bazel/log_sink")
    elseif(_kind STREQUAL "bench")
      set(_case_names "downstream/bazel/bench")
    else()
      set(_case_names "downstream/bazel/jitter")
    endif()
    foreach(_case_name IN LISTS _case_names)
      execute_process(
        COMMAND "${_binary}" "--run=${_case_name}" "--kind=${_kind}"
        WORKING_DIRECTORY "${_workspace_dir}"
        RESULT_VARIABLE _case_rc
        OUTPUT_VARIABLE _case_out
        ERROR_VARIABLE _case_err)
      if(NOT _case_rc EQUAL 0)
        message(FATAL_ERROR
          "Running ${_binary} ${_case_name} (${_kind}) failed.\n"
          "stdout:\n${_case_out}\n"
          "stderr:\n${_case_err}")
      endif()
    endforeach()
  endforeach()
endforeach()
