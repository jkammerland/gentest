if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckXmakeXrepoConsumer.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT)
  message(FATAL_ERROR "CheckXmakeXrepoConsumer.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED PROG OR "${PROG}" STREQUAL "")
  message(FATAL_ERROR "CheckXmakeXrepoConsumer.cmake: PROG not set")
endif()
include("${CMAKE_CURRENT_LIST_DIR}/ModuleArtifactManifestAssertions.cmake")

function(_gentest_run_or_fail)
  set(options "")
  set(oneValueArgs WORKING_DIRECTORY LABEL)
  set(multiValueArgs COMMAND ENV)
  cmake_parse_arguments(RUN "${options}" "${oneValueArgs}" "${multiValueArgs}" ${ARGN})
  if(NOT RUN_COMMAND)
    message(FATAL_ERROR "_gentest_run_or_fail: COMMAND is required")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${RUN_ENV} ${RUN_COMMAND}
    WORKING_DIRECTORY "${RUN_WORKING_DIRECTORY}"
    RESULT_VARIABLE _run_rc
    OUTPUT_VARIABLE _run_out
    ERROR_VARIABLE _run_err)
  if(NOT _run_rc EQUAL 0)
    message(FATAL_ERROR
      "${RUN_LABEL} failed.\n"
      "stdout:\n${_run_out}\n"
      "stderr:\n${_run_err}")
  endif()
  set(_gentest_last_stdout "${_run_out}" PARENT_SCOPE)
  set(_gentest_last_stderr "${_run_err}" PARENT_SCOPE)
endfunction()

find_program(_xmake NAMES xmake)
if(NOT _xmake)
  message(STATUS "GENTEST_SKIP_TEST: xmake not found; skipping Xmake xrepo consumer smoke check.")
  return()
endif()
find_program(_ninja NAMES ninja ninja-build)
if(NOT _ninja)
  message(STATUS "GENTEST_SKIP_TEST: ninja not found; skipping Xmake xrepo consumer smoke check.")
  return()
endif()

set(_codegen "${PROG}")
if(NOT IS_ABSOLUTE "${_codegen}")
  get_filename_component(_codegen "${_codegen}" REALPATH BASE_DIR "${CMAKE_BINARY_DIR}")
endif()
if(NOT EXISTS "${_codegen}")
  message(FATAL_ERROR "CheckXmakeXrepoConsumer.cmake: resolved codegen path does not exist: ${_codegen}")
endif()

set(_gentest_clang_search_paths "")
foreach(_compiler_path IN ITEMS "${CXX_COMPILER}" "${C_COMPILER}")
  if(_compiler_path)
    get_filename_component(_compiler_realpath "${_compiler_path}" REALPATH)
    if(_compiler_realpath)
      get_filename_component(_compiler_dir "${_compiler_realpath}" DIRECTORY)
    else()
      get_filename_component(_compiler_dir "${_compiler_path}" DIRECTORY)
    endif()
    list(APPEND _gentest_clang_search_paths "${_compiler_dir}")
  endif()
endforeach()
foreach(_cmake_dir IN ITEMS "${Clang_DIR}" "${LLVM_DIR}")
  if(_cmake_dir)
    get_filename_component(_llvm_prefix "${_cmake_dir}" DIRECTORY)
    get_filename_component(_llvm_prefix "${_llvm_prefix}" DIRECTORY)
    get_filename_component(_llvm_prefix "${_llvm_prefix}" DIRECTORY)
    list(APPEND _gentest_clang_search_paths "${_llvm_prefix}/bin")
  endif()
endforeach()
if(APPLE)
  list(APPEND _gentest_clang_search_paths
    /opt/homebrew/opt/llvm@23/bin
    /opt/homebrew/opt/llvm@22/bin
    /opt/homebrew/opt/llvm@21/bin
    /opt/homebrew/opt/llvm@20/bin
    /usr/local/opt/llvm/bin)
endif()
list(APPEND _gentest_clang_search_paths
  /usr/bin
  /bin
  /usr/lib64/llvm23/bin
  /usr/lib64/llvm22/bin
  /usr/lib64/llvm21/bin
  /usr/lib64/llvm20/bin
  /usr/lib/llvm-23/bin
  /usr/lib/llvm-22/bin
  /usr/lib/llvm-21/bin
  /usr/lib/llvm-20/bin)
list(REMOVE_DUPLICATES _gentest_clang_search_paths)

# Prefer the configured LLVM directory, even when only system tools have version suffixes.
find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_cxx)
  find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
endif()
if(NOT _clang_cxx)
  message(STATUS "GENTEST_SKIP_TEST: clang++ not found; skipping Xmake xrepo consumer smoke check.")
  return()
endif()

find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_cc)
  find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang)
endif()
if(NOT _clang_cc)
  message(STATUS "GENTEST_SKIP_TEST: clang not found; skipping Xmake xrepo consumer smoke check.")
  return()
endif()

find_program(_clang_scan_deps NAMES clang-scan-deps-23 clang-scan-deps-22 clang-scan-deps-21 clang-scan-deps-20 clang-scan-deps-19 clang-scan-deps
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_scan_deps)
  find_program(_clang_scan_deps NAMES clang-scan-deps-23 clang-scan-deps-22 clang-scan-deps-21 clang-scan-deps-20 clang-scan-deps-19 clang-scan-deps)
endif()

set(_root "${BUILD_ROOT}")
set(_producer_root "${_root}/xrepo_pkg")
set(_producer_build_dir "${_producer_root}/b")
set(_install_prefix "${_producer_root}/i")
set(_workspace_dir "${_root}/xrepo_ws")
set(_out_dir "${_workspace_dir}/build")
set(_xmake_global_dir "${_root}/xrepo_xg")
if(WIN32)
  set(_producer_root "${_root}/xp")
  set(_producer_build_dir "${_producer_root}/b")
  set(_install_prefix "${_producer_root}/i")
  set(_workspace_dir "${_root}/xw")
  set(_out_dir "${_workspace_dir}/b")
  set(_xmake_global_dir "${_root}/xg")
endif()
file(REMOVE_RECURSE "${_producer_root}" "${_workspace_dir}" "${_out_dir}" "${_xmake_global_dir}")
file(MAKE_DIRECTORY "${_workspace_dir}" "${_out_dir}/tmp")

set(_producer_cache_args
  "-G" "Ninja"
  "-DCMAKE_MAKE_PROGRAM=${_ninja}"
  "-DCMAKE_C_COMPILER=${_clang_cc}"
  "-DCMAKE_CXX_COMPILER=${_clang_cxx}"
  "-DCMAKE_BUILD_TYPE=Debug"
  "-Dgentest_INSTALL=ON"
  "-Dgentest_BUILD_TESTING=OFF"
  "-DGENTEST_BUILD_CODEGEN=ON"
  "-DGENTEST_ENABLE_PUBLIC_MODULES=ON"
  "-DCMAKE_INSTALL_PREFIX=${_install_prefix}")
if(DEFINED LLVM_DIR AND NOT "${LLVM_DIR}" STREQUAL "")
  list(APPEND _producer_cache_args "-DLLVM_DIR=${LLVM_DIR}")
endif()
if(DEFINED Clang_DIR AND NOT "${Clang_DIR}" STREQUAL "")
  list(APPEND _producer_cache_args "-DClang_DIR=${Clang_DIR}")
endif()
if(_clang_scan_deps)
  list(APPEND _producer_cache_args "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_clang_scan_deps}")
endif()

_gentest_run_or_fail(
  LABEL "Configure staged gentest install for xrepo consumer"
  WORKING_DIRECTORY "${SOURCE_DIR}"
  COMMAND "${CMAKE_COMMAND}" -S "${SOURCE_DIR}" -B "${_producer_build_dir}" ${_producer_cache_args})
_gentest_run_or_fail(
  LABEL "Build and install staged gentest prefix for xrepo consumer"
  WORKING_DIRECTORY "${SOURCE_DIR}"
  COMMAND "${CMAKE_COMMAND}" --build "${_producer_build_dir}" --target install)

if(NOT EXISTS "${_install_prefix}/share/gentest/xmake/gentest.lua")
  message(FATAL_ERROR
    "Staged gentest install did not include the Xmake helper payload at "
    "'${_install_prefix}/share/gentest/xmake/gentest.lua'.")
endif()

file(COPY "${SOURCE_DIR}/tests/downstream/xmake_xrepo_consumer/" DESTINATION "${_workspace_dir}")
file(MAKE_DIRECTORY "${_workspace_dir}/.gentest_support")
file(COPY "${_install_prefix}/share/gentest/xmake/" DESTINATION "${_workspace_dir}/.gentest_support")

# Register the negative control before Xmake configures the scratch project.
file(APPEND "${_workspace_dir}/xmake.lua" [=[

gentest_add_death_test({
    name = "downstream_death_wrong_output", suite = "gentest_installed_header_only",
    case = "downstream/death/exit", expect = "missing diagnostic",
})
]=])

set(_xmake_env
  "GENTEST_XREPO_PREFIX=${_install_prefix}"
  "GENTEST_XREPO_STAGED_PREFIX=${_install_prefix}"
  "GENTEST_CODEGEN_HOST_CLANG=${_clang_cxx}"
  "CC=${_clang_cc}"
  "CXX=${_clang_cxx}"
  "TMPDIR=${_out_dir}/tmp"
  "XMAKE_GLOBALDIR=${_xmake_global_dir}")
if(WIN32)
  list(APPEND _xmake_env
    "GENTEST_XMAKE_WINDOWS_RUNTIME=MT"
    "GENTEST_XMAKE_WINDOWS_DEFINES=FMT_USE_CONSTEVAL=0;_ITERATOR_DEBUG_LEVEL=0;_HAS_ITERATOR_DEBUGGING=0")
endif()
if(_clang_scan_deps)
  list(APPEND _xmake_env "GENTEST_CODEGEN_CLANG_SCAN_DEPS=${_clang_scan_deps}")
endif()

# Without an explicit project, Xmake selects the checkout's xmake.lua when the fixture is nested under it.
set(_xmake_project_args -P "${_workspace_dir}" -F "${_workspace_dir}/xmake.lua")
set(_xmake_config_args
  f ${_xmake_project_args} -o "${_out_dir}" -m debug -c -y
  "--cc=${_clang_cc}"
  "--cxx=${_clang_cxx}")
set(_xmake_build_args build ${_xmake_project_args} -y -vD)
set(_xmake_test_args test ${_xmake_project_args} -y)
if(APPLE OR WIN32)
  list(APPEND _xmake_config_args "--toolchain=llvm")
endif()
if(APPLE)
  get_filename_component(_clang_bin_dir "${_clang_cxx}" DIRECTORY)
  get_filename_component(_clang_prefix "${_clang_bin_dir}" DIRECTORY)
  list(APPEND _xmake_config_args "--sdk=${_clang_prefix}")
endif()

_gentest_run_or_fail(
  LABEL "Configure Xmake xrepo downstream consumer"
  WORKING_DIRECTORY "${_workspace_dir}"
  ENV ${_xmake_env}
  COMMAND "${_xmake}" ${_xmake_config_args})

# Start with the module suite so its generated mock dependency must work on a clean build.
foreach(_target IN ITEMS
    gentest_xrepo_module
    gentest_xrepo_runtime
    gentest_installed_header_only
    gentest_xrepo_header_mocks
    gentest_xrepo_header
    gentest_xrepo_header_only)
  _gentest_run_or_fail(
    LABEL "Build Xmake xrepo target ${_target}"
    WORKING_DIRECTORY "${_workspace_dir}"
    ENV ${_xmake_env}
    COMMAND "${_xmake}" ${_xmake_build_args} ${_target})
  string(APPEND _build_log "${_gentest_last_stdout}\n${_gentest_last_stderr}\n")

  # Shared fmt and some linkers can hide an invalid static archive order.
  if(_target STREQUAL "gentest_xrepo_runtime" AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    if(NOT _gentest_last_stdout MATCHES "-lgentest_runtimed?[ \t][^\n]*-lfmt")
      message(FATAL_ERROR "Expected fmt after the gentest runtime on the link line.\n${_gentest_last_stdout}")
    endif()
  endif()

  if(_target STREQUAL "gentest_xrepo_module")
    set(_module_suite_build_log "${_gentest_last_stdout}\n${_gentest_last_stderr}")
  endif()
endforeach()

set(_generated_glob_root "${_out_dir}/gen/*/*/*")
set(_header_mock_leaf "consumer_header_mocks")
set(_header_leaf "consumer_header")
set(_header_only_leaf "consumer_header_only")
set(_module_mock_leaf "consumer_module_mocks")
set(_module_leaf "consumer_module")
if(WIN32)
  set(_generated_glob_root "${_out_dir}/g/*/*/*")
  set(_header_mock_leaf "tm")
  set(_header_leaf "t")
  set(_header_only_leaf "ho")
  set(_module_mock_leaf "mm")
  set(_module_leaf "m")
endif()

string(FIND "${_build_log}" "--host-clang" _host_clang_flag_pos)
string(FIND "${_build_log}" "${_clang_cxx}" _host_clang_path_pos)
if(_host_clang_flag_pos EQUAL -1 OR _host_clang_path_pos EQUAL -1)
  message(FATAL_ERROR
    "Xmake xrepo downstream build did not forward the explicit host clang path to gentest_codegen.\n"
    "Expected host clang: ${_clang_cxx}\n"
    "log:\n${_build_log}")
endif()
if(_clang_scan_deps)
  string(FIND "${_build_log}" "${_clang_scan_deps}" _scan_deps_path_pos)
  if(_scan_deps_path_pos EQUAL -1)
    message(FATAL_ERROR
      "Xmake xrepo downstream build did not forward the explicit clang-scan-deps path to gentest_codegen.\n"
      "Expected clang-scan-deps: ${_clang_scan_deps}\n"
      "log:\n${_build_log}")
  endif()
endif()
# The single suite build must run both generators, each with its compile database.
foreach(_phase IN ITEMS --mock-aggregate-module-output --module-registration-output)
  if(NOT _module_suite_build_log MATCHES "(${_phase}[^\n]*--compdb|--compdb[^\n]*${_phase})")
    message(FATAL_ERROR "Missing --compdb on the ${_phase} command:\n${_module_suite_build_log}")
  endif()
endforeach()

foreach(_expected_glob IN ITEMS
    "${_generated_glob_root}/${_header_mock_leaf}/gentest_xrepo_mocks.hpp"
    "${_generated_glob_root}/${_header_mock_leaf}/xrepo_header_mocks_anchor.cpp"
    "${_generated_glob_root}/${_header_mock_leaf}/xrepo_header_mocks_mock_registry.hpp"
    "${_generated_glob_root}/${_header_mock_leaf}/xrepo_header_mocks_mock_impl.hpp"
    "${_generated_glob_root}/${_header_leaf}/tu_0000_cases.header_registration.gentest.cpp"
    "${_generated_glob_root}/${_header_only_leaf}/tu_0000_header_only_cases.header_registration.gentest.cpp"
    "${_generated_glob_root}/${_header_only_leaf}/gentest_xrepo_header_only.artifact_manifest.json"
    "${_generated_glob_root}/${_module_mock_leaf}/downstream/xrepo/consumer_mocks.cppm"
    "${_generated_glob_root}/${_module_mock_leaf}/tu_0000_service_module.module.gentest.cppm"
    "${_generated_glob_root}/${_module_mock_leaf}/tu_0001_module_mock_defs.module.gentest.cppm"
    "${_generated_glob_root}/${_module_leaf}/tu_0000_cases.registration.gentest.cpp"
    "${_generated_glob_root}/${_module_leaf}/gentest_xrepo_module.artifact_manifest.json"
    "${_generated_glob_root}/${_module_leaf}/tu_0000_cases.gentest.h")
  file(GLOB _expected_matches LIST_DIRECTORIES FALSE "${_expected_glob}")
  list(LENGTH _expected_matches _expected_match_count)
  if(NOT _expected_match_count EQUAL 1)
    message(FATAL_ERROR
      "Xmake xrepo downstream build did not produce expected artifact '${_expected_glob}'.\n"
      "Matches:\n${_expected_matches}\n"
      "log:\n${_build_log}")
  endif()
endforeach()

file(GLOB _header_anchor_matches LIST_DIRECTORIES FALSE
  "${_generated_glob_root}/${_header_mock_leaf}/xrepo_header_mocks_anchor.cpp")
list(GET _header_anchor_matches 0 _header_anchor)
file(READ "${_header_anchor}" _header_anchor_contents)
if(NOT _header_anchor_contents MATCHES "#include \"gentest_xrepo_mocks\\.hpp\"")
  message(FATAL_ERROR
    "The Xmake xrepo mock anchor must include its generated public header by a relocatable sibling path.\n"
    "${_header_anchor_contents}")
endif()

file(GLOB _module_manifest_matches
  LIST_DIRECTORIES FALSE
  "${_generated_glob_root}/${_module_leaf}/gentest_xrepo_module.artifact_manifest.json")
list(LENGTH _module_manifest_matches _module_manifest_count)
if(NOT _module_manifest_count EQUAL 1)
  message(FATAL_ERROR
    "Expected exactly one Xmake xrepo module artifact manifest, found ${_module_manifest_count}.\n"
    "Matches:\n${_module_manifest_matches}")
endif()
list(GET _module_manifest_matches 0 _module_manifest)
gentest_expect_module_artifact_manifest(
  "${_module_manifest}"
  "downstream.xrepo.consumer_cases"
  "gentest_xrepo_module:"
  "cases.cppm"
  "${_module_leaf}/tu_0000_cases.registration.gentest.cpp")

function(_gentest_find_single_binary out_var glob_a glob_b label)
  file(GLOB_RECURSE _binary_matches LIST_DIRECTORIES FALSE "${glob_a}" "${glob_b}")
  list(FILTER _binary_matches EXCLUDE REGEX "\\.(o|obj|a|lib|pdb|ilk)$")
  list(LENGTH _binary_matches _binary_count)
  if(NOT _binary_count EQUAL 1)
    message(FATAL_ERROR
      "${label} was not produced exactly once.\n"
      "Matches:\n${_binary_matches}")
  endif()
  list(GET _binary_matches 0 _binary_path)
  set(${out_var} "${_binary_path}" PARENT_SCOPE)
endfunction()

_gentest_find_single_binary(_header_bin
  "${_out_dir}/**/gentest_xrepo_header"
  "${_out_dir}/**/gentest_xrepo_header.exe"
  "Xmake xrepo header consumer binary")
_gentest_find_single_binary(_module_bin
  "${_out_dir}/**/gentest_xrepo_module"
  "${_out_dir}/**/gentest_xrepo_module.exe"
  "Xmake xrepo module consumer binary")
_gentest_find_single_binary(_header_only_bin
  "${_out_dir}/**/gentest_xrepo_header_only"
  "${_out_dir}/**/gentest_xrepo_header_only.exe"
  "Xmake xrepo header-only consumer binary")

# Exercise package-only and helper-only linkage independently; otherwise either
# path could supply a dependency missing from the other.
_gentest_find_single_binary(_runtime_bin
  "${_out_dir}/**/gentest_xrepo_runtime"
  "${_out_dir}/**/gentest_xrepo_runtime.exe"
  "Xmake xrepo runtime consumer binary")
_gentest_run_or_fail(
  LABEL "Run Xmake xrepo runtime consumer"
  WORKING_DIRECTORY "${_workspace_dir}"
  COMMAND "${_runtime_bin}")

_gentest_find_single_binary(_installed_header_only_bin
  "${_out_dir}/**/gentest_installed_header_only"
  "${_out_dir}/**/gentest_installed_header_only.exe"
  "Xmake installed helper consumer binary")
_gentest_run_or_fail(
  LABEL "Run Xmake installed helper case"
  WORKING_DIRECTORY "${_workspace_dir}"
  COMMAND "${_installed_header_only_bin}" "--run=downstream/xrepo/header_only" "--kind=test")

# Xmake represents a runtime skip as a successful test with the supervisor's diagnostic.
_gentest_run_or_fail(
  LABEL "Run native Xmake death tests" WORKING_DIRECTORY "${_workspace_dir}" ENV ${_xmake_env}
  COMMAND "${_xmake}" ${_xmake_test_args} downstream_death_exit/death downstream_death_skip/death)
if(NOT _gentest_last_stdout MATCHES "Death test passed: downstream/death/exit"
   OR NOT _gentest_last_stdout MATCHES "\\[ SKIP \\] downstream/death/skip")
  message(FATAL_ERROR "Missing native Xmake death test verdicts.\n${_gentest_last_stdout}\n${_gentest_last_stderr}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env} "${_xmake}" ${_xmake_test_args} downstream_death_wrong_output/death
  WORKING_DIRECTORY "${_workspace_dir}"
  RESULT_VARIABLE _wrong_rc OUTPUT_VARIABLE _wrong_out ERROR_VARIABLE _wrong_err)
if(_wrong_rc EQUAL 0 OR NOT "${_wrong_out}\n${_wrong_err}" MATCHES "Expected substring not found in output: missing diagnostic")
  message(FATAL_ERROR "Xmake did not reject the missing diagnostic.\n${_wrong_out}\n${_wrong_err}")
endif()

foreach(_case IN ITEMS
    "downstream/xrepo/test"
    "downstream/xrepo/mock"
    "downstream/xrepo/log_sink"
    "downstream/xrepo/bench"
    "downstream/xrepo/jitter")
  if(_case MATCHES "/bench$")
    set(_kind_arg "--kind=bench")
  elseif(_case MATCHES "/jitter$")
    set(_kind_arg "--kind=jitter")
  else()
    set(_kind_arg "--kind=test")
  endif()
  foreach(_binary IN ITEMS "${_header_bin}" "${_module_bin}")
    _gentest_run_or_fail(
      LABEL "Run ${_binary} case ${_case}"
      WORKING_DIRECTORY "${_workspace_dir}"
      COMMAND "${_binary}" "--run=${_case}" "${_kind_arg}")
  endforeach()
endforeach()

foreach(_binary IN ITEMS "${_header_bin}" "${_module_bin}")
  _gentest_run_or_fail(
    LABEL "List ${_binary} cases"
    WORKING_DIRECTORY "${_workspace_dir}"
    COMMAND "${_binary}" --list)
  foreach(_expected IN ITEMS
      "downstream/xrepo/test"
      "downstream/xrepo/mock"
      "downstream/xrepo/log_sink"
      "downstream/xrepo/bench"
      "downstream/xrepo/jitter")
    string(FIND "${_gentest_last_stdout}" "${_expected}" _expected_pos)
    if(_expected_pos EQUAL -1)
      message(FATAL_ERROR
        "Listing for '${_binary}' is missing '${_expected}'.\n"
        "stdout:\n${_gentest_last_stdout}")
    endif()
  endforeach()
endforeach()

_gentest_run_or_fail(
  LABEL "Run Xmake xrepo header-only case"
  WORKING_DIRECTORY "${_workspace_dir}"
  COMMAND "${_header_only_bin}" "--run=downstream/xrepo/header_only" "--kind=test")
_gentest_run_or_fail(
  LABEL "List Xmake xrepo header-only cases"
  WORKING_DIRECTORY "${_workspace_dir}"
  COMMAND "${_header_only_bin}" --list)
string(FIND "${_gentest_last_stdout}" "downstream/xrepo/header_only" _header_only_list_pos)
if(_header_only_list_pos EQUAL -1)
  message(FATAL_ERROR
    "Listing for '${_header_only_bin}' is missing 'downstream/xrepo/header_only'.\n"
    "stdout:\n${_gentest_last_stdout}")
endif()
