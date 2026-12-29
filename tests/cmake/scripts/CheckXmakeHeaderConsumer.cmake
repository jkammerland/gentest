if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckXmakeHeaderConsumer.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED PROG OR "${PROG}" STREQUAL "")
  message(FATAL_ERROR "CheckXmakeHeaderConsumer.cmake: PROG not set")
endif()

set(_codegen "${PROG}")
if(NOT IS_ABSOLUTE "${_codegen}")
  get_filename_component(_codegen "${_codegen}" REALPATH BASE_DIR "${CMAKE_BINARY_DIR}")
endif()
if(NOT EXISTS "${_codegen}")
  message(FATAL_ERROR "CheckXmakeHeaderConsumer.cmake: resolved codegen path does not exist: ${_codegen}")
endif()

function(_gentest_resolve_xmake_test_tool out_var raw_value label)
  if("${raw_value}" STREQUAL "")
    set(${out_var} "" PARENT_SCOPE)
    return()
  endif()

  if(IS_ABSOLUTE "${raw_value}")
    if(NOT EXISTS "${raw_value}")
      message(FATAL_ERROR
        "CheckXmakeHeaderConsumer.cmake: ${label} does not exist: ${raw_value}")
    endif()
    set(${out_var} "${raw_value}" PARENT_SCOPE)
    return()
  endif()

  find_program(_resolved_tool NAMES "${raw_value}" NO_CACHE)
  if(NOT _resolved_tool)
    message(FATAL_ERROR
      "CheckXmakeHeaderConsumer.cmake: failed to resolve ${label} from '${raw_value}'.")
  endif()
  set(${out_var} "${_resolved_tool}" PARENT_SCOPE)
endfunction()

function(_gentest_prepare_xmake_workspace out_var source_dir workspace_root)
  set(_project_dir "${workspace_root}/xw")
  file(REMOVE_RECURSE "${_project_dir}")
  file(MAKE_DIRECTORY "${_project_dir}")
  foreach(_entry IN ITEMS
      cmake CMakeLists.txt CMakePresets.json docs include src tests third_party tools vcpkg.json xmake xmake.lua)
    if(EXISTS "${source_dir}/${_entry}")
      file(COPY "${source_dir}/${_entry}" DESTINATION "${_project_dir}")
    endif()
  endforeach()
  file(COPY "${source_dir}/examples/13_notifications" DESTINATION "${_project_dir}/examples")
  set(${out_var} "${_project_dir}" PARENT_SCOPE)
endfunction()

if(REQUIRE_XMAKE)
  find_program(_xmake NAMES xmake REQUIRED)
  _gentest_resolve_xmake_test_tool(_clang_cxx "${GENTEST_CODEGEN_HOST_CLANG}" "host Clang")
  _gentest_resolve_xmake_test_tool(_clang_cc "${C_COMPILER}" "C compiler")
  if(NOT _clang_cc OR NOT _clang_cxx)
    message(FATAL_ERROR "The required Xmake check needs both the C compiler and host Clang.")
  endif()
else()
  find_program(_xmake NAMES xmake)
endif()
if(NOT _xmake)
  message(STATUS "GENTEST_SKIP_TEST: xmake not found; skipping Xmake header consumer smoke check.")
  return()
endif()

set(_gentest_xmake_root "${CMAKE_CURRENT_BINARY_DIR}")
if(DEFINED BUILD_ROOT AND NOT "${BUILD_ROOT}" STREQUAL "")
  set(_gentest_xmake_root "${BUILD_ROOT}")
endif()

# Isolate header edits from the checkout and concurrent builds.
_gentest_prepare_xmake_workspace(_project_dir "${SOURCE_DIR}" "${_gentest_xmake_root}")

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

find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_cxx)
  find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
endif()
if(NOT _clang_cxx)
  message(STATUS "GENTEST_SKIP_TEST: clang++ not found; skipping Xmake header consumer smoke check.")
  return()
endif()

find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_cc)
  find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang)
endif()
if(NOT _clang_cc)
  message(STATUS "GENTEST_SKIP_TEST: clang not found; skipping Xmake header consumer smoke check.")
  return()
endif()

set(_target_cxx "${_clang_cxx}")
set(_target_cc "${_clang_cc}")
set(_configured_target_cc "$ENV{GENTEST_XMAKE_TEST_TARGET_CC}")
set(_configured_target_cxx "$ENV{GENTEST_XMAKE_TEST_TARGET_CXX}")
set(_has_configured_target_cc FALSE)
set(_has_configured_target_cxx FALSE)
if(NOT "${_configured_target_cc}" STREQUAL "")
  set(_has_configured_target_cc TRUE)
endif()
if(NOT "${_configured_target_cxx}" STREQUAL "")
  set(_has_configured_target_cxx TRUE)
endif()
if(_has_configured_target_cc AND NOT _has_configured_target_cxx)
  message(FATAL_ERROR
    "CheckXmakeHeaderConsumer.cmake: GENTEST_XMAKE_TEST_TARGET_CC and "
    "GENTEST_XMAKE_TEST_TARGET_CXX must be set together.")
endif()
if(_has_configured_target_cxx AND NOT _has_configured_target_cc)
  message(FATAL_ERROR
    "CheckXmakeHeaderConsumer.cmake: GENTEST_XMAKE_TEST_TARGET_CC and "
    "GENTEST_XMAKE_TEST_TARGET_CXX must be set together.")
endif()
if(NOT "${_configured_target_cc}" STREQUAL "")
  _gentest_resolve_xmake_test_tool(_target_cc "${_configured_target_cc}" "GENTEST_XMAKE_TEST_TARGET_CC")
  _gentest_resolve_xmake_test_tool(_target_cxx "${_configured_target_cxx}" "GENTEST_XMAKE_TEST_TARGET_CXX")
endif()

set(_out_dir "${_gentest_xmake_root}/tmp_xmake_header_consumer")
set(_xmake_global_dir "${_gentest_xmake_root}/xg")
if(WIN32)
  set(_out_dir "${_gentest_xmake_root}/b")
endif()
file(REMOVE_RECURSE "${_out_dir}")
file(REMOVE_RECURSE "${_xmake_global_dir}")
file(MAKE_DIRECTORY "${_out_dir}/tmp")

# Exercise the helper with two independent scan inputs in the isolated checkout.
file(WRITE "${_project_dir}/tests/consumer/extra.hpp" "#pragma once\n")
file(WRITE "${_project_dir}/tests/consumer/keep.hpp" "#pragma once\n")
file(APPEND "${_project_dir}/xmake.lua" [=[

local function discovery_suite(name, incremental)
    target(name)
    set_kind("binary")
    gentest_apply_windows_llvm_toolchain()
    gentest_attach_codegen({
        name = name,
        incremental = incremental,
        kind = incremental == false and "textual" or "headers",
        headerfiles = {"tests/consumer/header_only_cases.hpp", "tests/consumer/extra.hpp", "tests/consumer/keep.hpp"},
        output_dir = path.join(current_gen_root(), name),
        deps = {"gentest_main"},
    })
end
discovery_suite("discovery")
discovery_suite("uncached", false)
]=])

set(_xmake_env
  "GENTEST_CODEGEN_LOG_CACHE=1"
  "GENTEST_CODEGEN=${_codegen}"
  "GENTEST_CODEGEN_HOST_CLANG=${_clang_cxx}"
  "GENTEST_CODEGEN_CLANG_SCAN_DEPS=${_out_dir}/must-not-be-resolved-clang-scan-deps"
  "GENTEST_XMAKE_SKIP_MODULE_TARGETS=1"
  "GENTEST_STRICT_FIXTURE=0"
  "CC=${_target_cc}"
  "CXX=${_target_cxx}"
  "TMPDIR=${_out_dir}/tmp"
  "XMAKE_GLOBALDIR=${_xmake_global_dir}")

set(_xmake_config_args
  f -P "${_project_dir}" -F "${_project_dir}/xmake.lua" -o "${_out_dir}" -m debug -c -y
  "--cc=${_target_cc}"
  "--cxx=${_target_cxx}")
set(_xmake_build_args
  build -P "${_project_dir}" -F "${_project_dir}/xmake.lua" -y -vD)
if(WIN32)
  set(_xmake_config_args
    f -P . -F xmake.lua -o "${_out_dir}" -m debug -c -y
    "--cc=${_target_cc}"
    "--cxx=${_target_cxx}")
  set(_xmake_build_args
    build -P . -F xmake.lua -y -vD)
  list(APPEND _xmake_config_args "--toolchain=llvm")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env
          ${_xmake_env}
          "${_xmake}" ${_xmake_config_args}
  WORKING_DIRECTORY "${_project_dir}"
  RESULT_VARIABLE _cfg_rc
  OUTPUT_VARIABLE _cfg_out
  ERROR_VARIABLE _cfg_err)
if(NOT _cfg_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake configure failed for the header consumer smoke check.\n"
    "stdout:\n${_cfg_out}\n"
    "stderr:\n${_cfg_err}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env
          ${_xmake_env}
          "${_xmake}" ${_xmake_build_args}
          gentest_consumer_header_mocks_xmake
  WORKING_DIRECTORY "${_project_dir}"
  RESULT_VARIABLE _mock_build_rc
  OUTPUT_VARIABLE _mock_build_out
  ERROR_VARIABLE _mock_build_err)
if(NOT _mock_build_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake build failed for gentest_consumer_header_mocks_xmake.\n"
    "stdout:\n${_mock_build_out}\n"
    "stderr:\n${_mock_build_err}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env
          ${_xmake_env}
          "${_xmake}" ${_xmake_build_args}
          gentest_consumer_header_xmake
  WORKING_DIRECTORY "${_project_dir}"
  RESULT_VARIABLE _build_rc
  OUTPUT_VARIABLE _build_out
  ERROR_VARIABLE _build_err)
if(NOT _build_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake build failed for gentest_consumer_header_xmake.\n"
    "stdout:\n${_build_out}\n"
    "stderr:\n${_build_err}")
endif()

set(_build_log "${_mock_build_out}\n${_mock_build_err}\n${_build_out}\n${_build_err}")
string(FIND "${_build_log}" "--host-clang" _host_clang_flag_pos)
string(FIND "${_build_log}" "${_clang_cxx}" _host_clang_path_pos)
if(_host_clang_flag_pos EQUAL -1 OR _host_clang_path_pos EQUAL -1)
  message(FATAL_ERROR
    "xmake header consumer build did not forward the explicit host clang path to gentest_codegen.\n"
    "Expected host clang: ${_clang_cxx}\n"
    "stdout:\n${_build_out}\n"
    "stderr:\n${_build_err}")
endif()
string(FIND "${_build_log}" "--clang-scan-deps" _scan_deps_flag_pos)
string(FIND "${_build_log}" "must-not-be-resolved-clang-scan-deps" _scan_deps_path_pos)
if(NOT _scan_deps_flag_pos EQUAL -1 OR NOT _scan_deps_path_pos EQUAL -1)
  message(FATAL_ERROR
    "xmake header codegen must not resolve or forward clang-scan-deps.\n${_build_log}")
endif()
foreach(_expected IN ITEMS
    "-DGENTEST_XMAKE_HEADER_MOCKS_DEFINE=1"
    "-DGENTEST_XMAKE_HEADER_MOCKS_CODEGEN=1"
    "-DGENTEST_XMAKE_HEADER_CONSUMER_DEFINE=1"
    "-DGENTEST_XMAKE_HEADER_CONSUMER_CODEGEN=1")
  string(FIND "${_build_log}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "xmake header consumer build did not pass through expected codegen flag '${_expected}'.\n"
      "stdout:\n${_build_out}\n"
      "stderr:\n${_build_err}")
  endif()
endforeach()

set(_generated_glob_root "${_out_dir}/gen/*/*/*")
if(WIN32)
  set(_generated_glob_root "${_out_dir}/g/*/*/*")
endif()

foreach(_expected_glob IN ITEMS
    "${_generated_glob_root}/consumer_header_mocks/gentest_consumer_mocks.hpp"
    "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_defs_input.cpp"
    "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_anchor.cpp"
    "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_mock_registry.hpp"
    "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_mock_impl.hpp"
    "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_mock_registry__domain_0000_header.hpp"
    "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_mock_impl__domain_0000_header.hpp"
    "${_generated_glob_root}/consumer_header/tu_0000_cases.header_registration.gentest.cpp")
  file(GLOB _expected_matches LIST_DIRECTORIES FALSE "${_expected_glob}")
  list(LENGTH _expected_matches _expected_match_count)
  if(NOT _expected_match_count EQUAL 1)
    message(FATAL_ERROR
      "xmake header consumer build did not produce expected mock/codegen artifact '${_expected_glob}'.\n"
      "Matches:\n${_expected_matches}\n"
      "stdout:\n${_build_out}\n"
      "stderr:\n${_build_err}")
  endif()
endforeach()

file(GLOB _anchor_matches LIST_DIRECTORIES FALSE
  "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_anchor.cpp")
list(GET _anchor_matches 0 _anchor_source)
file(READ "${_anchor_source}" _anchor_contents)
if(NOT _anchor_contents MATCHES "#include \"gentest_consumer_mocks\\.hpp\"")
  message(FATAL_ERROR
    "The Xmake mock anchor must include its generated public header by a relocatable sibling path.\n${_anchor_contents}")
endif()

file(GLOB _public_header_matches LIST_DIRECTORIES FALSE
  "${_generated_glob_root}/consumer_header_mocks/gentest_consumer_mocks.hpp")
list(GET _public_header_matches 0 _public_header)
file(READ "${_public_header}" _public_header_contents)
if(NOT _public_header_contents MATCHES "consumer_header_mocks_defs_input\\.cpp")
  message(FATAL_ERROR "The header mock public header did not include the aggregate definitions source.\n${_public_header_contents}")
endif()

file(GLOB _mock_impl_matches LIST_DIRECTORIES FALSE
  "${_generated_glob_root}/consumer_header_mocks/consumer_header_mocks_mock_impl__domain_0000_header.hpp")
list(GET _mock_impl_matches 0 _mock_impl)
file(READ "${_mock_impl}" _mock_impl_contents)
if(NOT _mock_impl_contents MATCHES "AdditionalService")
  message(FATAL_ERROR "The second header mock definitions file was not processed by codegen.\n${_mock_impl_contents}")
endif()

file(GLOB_RECURSE _consumer_bins
  LIST_DIRECTORIES FALSE
  "${_out_dir}/gentest_consumer_header_xmake"
  "${_out_dir}/gentest_consumer_header_xmake.exe")
list(LENGTH _consumer_bins _consumer_bin_count)
if(NOT _consumer_bin_count EQUAL 1)
  message(FATAL_ERROR
    "Expected exactly one built Xmake header consumer binary, found ${_consumer_bin_count}.\n"
    "Candidates:\n${_consumer_bins}")
endif()
list(GET _consumer_bins 0 _consumer_bin)

execute_process(
  COMMAND "${_consumer_bin}" --list
  RESULT_VARIABLE _list_rc
  OUTPUT_VARIABLE _list_out
  ERROR_VARIABLE _list_err)
if(NOT _list_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Xmake header consumer listing failed.\n"
    "stdout:\n${_list_out}\n"
    "stderr:\n${_list_err}")
endif()

foreach(_expected IN ITEMS
    "consumer/consumer/module_test"
    "consumer/consumer/module_mock"
    "consumer/consumer/log_sink"
    "consumer/consumer/module_bench"
    "consumer/consumer/module_jitter")
  string(FIND "${_list_out}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "The Xmake header consumer listing is missing '${_expected}'.\n"
      "stdout:\n${_list_out}")
  endif()
endforeach()

execute_process(
  COMMAND "${_consumer_bin}" --run=consumer/consumer/module_test --kind=test
  RESULT_VARIABLE _module_test_rc
  OUTPUT_VARIABLE _module_test_out
  ERROR_VARIABLE _module_test_err)
if(NOT _module_test_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Xmake header consumer plain test case failed.\n"
    "stdout:\n${_module_test_out}\n"
    "stderr:\n${_module_test_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=consumer/consumer/module_mock --kind=test
  RESULT_VARIABLE _test_rc
  OUTPUT_VARIABLE _test_out
  ERROR_VARIABLE _test_err)
if(NOT _test_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Xmake header consumer mock case failed.\n"
    "stdout:\n${_test_out}\n"
    "stderr:\n${_test_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=consumer/consumer/log_sink --kind=test
  RESULT_VARIABLE _log_sink_rc
  OUTPUT_VARIABLE _log_sink_out
  ERROR_VARIABLE _log_sink_err)
if(NOT _log_sink_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Xmake header consumer log sink case failed.\n"
    "stdout:\n${_log_sink_out}\n"
    "stderr:\n${_log_sink_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=consumer/consumer/module_bench --kind=bench
  RESULT_VARIABLE _bench_rc
  OUTPUT_VARIABLE _bench_out
  ERROR_VARIABLE _bench_err)
if(NOT _bench_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Xmake header consumer bench failed.\n"
    "stdout:\n${_bench_out}\n"
    "stderr:\n${_bench_err}")
endif()

execute_process(
  COMMAND "${_consumer_bin}" --run=consumer/consumer/module_jitter --kind=jitter
  RESULT_VARIABLE _jitter_rc
  OUTPUT_VARIABLE _jitter_out
  ERROR_VARIABLE _jitter_err)
if(NOT _jitter_rc EQUAL 0)
  message(FATAL_ERROR
    "Running the Xmake header consumer jitter case failed.\n"
    "stdout:\n${_jitter_out}\n"
    "stderr:\n${_jitter_err}")
endif()

function(_rebuild_header_consumer target)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
            "${_xmake}" ${_xmake_build_args} "${target}"
    WORKING_DIRECTORY "${_project_dir}"
    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "Xmake rebuild failed.\n${_out}\n${_err}")
  endif()
  set(_rebuild_log "${_out}\n${_err}" PARENT_SCOPE)
endfunction()

# Both commands use --tu-out-dir, including the mock dependency.
_rebuild_header_consumer(gentest_consumer_header_xmake)
if(_rebuild_log MATCHES "--tu-out-dir")
  message(FATAL_ERROR "Unchanged Xmake build reran codegen.\n${_rebuild_log}")
endif()

file(APPEND "${_project_dir}/tests/consumer/cases.hpp"
  "\nnamespace consumer { [[gentest::test]] inline void added_case() {} }\n")
_rebuild_header_consumer(gentest_consumer_header_xmake)
execute_process(COMMAND "${_consumer_bin}" --list OUTPUT_VARIABLE _updated_list COMMAND_ERROR_IS_FATAL ANY)
if(NOT _updated_list MATCHES "consumer/added_case")
  message(FATAL_ERROR "Xmake missed a test added in an included header.\n${_updated_list}")
endif()

file(REMOVE "${_mock_impl}")
_rebuild_header_consumer(gentest_consumer_header_xmake)
if(NOT EXISTS "${_mock_impl}")
  message(FATAL_ERROR "Xmake did not regenerate the deleted mock implementation.")
endif()

# A change in validation policy must take effect even without a source edit.
list(REMOVE_ITEM _xmake_env "GENTEST_STRICT_FIXTURE=0")
list(APPEND _xmake_env "GENTEST_STRICT_FIXTURE=1")
_rebuild_header_consumer(gentest_consumer_header_xmake)
if(NOT _rebuild_log MATCHES "--header-registration-output" OR NOT _rebuild_log MATCHES "--discover-mocks")
  message(FATAL_ERROR "Xmake ignored the change to GENTEST_STRICT_FIXTURE.")
endif()

_rebuild_header_consumer(discovery)
if(NOT _rebuild_log MATCHES "--incremental" OR NOT _rebuild_log MATCHES "discovery miss for")
  message(FATAL_ERROR "Expected incremental discovery for multiple headers by default.\n${_rebuild_log}")
endif()

file(APPEND "${_project_dir}/tests/consumer/extra.hpp"
  "namespace extra { [[gentest::test]] inline void extra_case() {} }\n")
_rebuild_header_consumer(discovery)
if(NOT _rebuild_log MATCHES "discovery hit for '[^']*header_only_cases[.]hpp'" OR
   NOT _rebuild_log MATCHES "discovery miss for '[^']*extra[.]hpp'")
  message(FATAL_ERROR "Expected only the edited header to be rediscovered.\n${_rebuild_log}")
endif()

file(GLOB _cache_dirs LIST_DIRECTORIES TRUE "${_generated_glob_root}/discovery/.gentest-discovery")
list(LENGTH _cache_dirs _count)
if(NOT _count EQUAL 1)
  message(FATAL_ERROR "Expected one discovery cache. Found ${_cache_dirs}")
endif()
# Remove two inputs after editing one of their generated registrations.
get_filename_component(_discovery_dir "${_cache_dirs}" DIRECTORY)
set(_removed "${_discovery_dir}/tu_0001_extra.header_registration.gentest.cpp")
set(_edited "${_discovery_dir}/tu_0002_keep.header_registration.gentest.cpp")
if(NOT EXISTS "${_removed}" OR NOT EXISTS "${_edited}")
  message(FATAL_ERROR "Missing registrations before shrinking the suite")
endif()
file(APPEND "${_edited}" "// user edit\n")
file(SHA256 "${_edited}" _before)
file(READ "${_project_dir}/xmake.lua" _project)
string(REPLACE [=[, "tests/consumer/extra.hpp", "tests/consumer/keep.hpp"]=] "" _smaller "${_project}")
file(WRITE "${_project_dir}/xmake.lua" "${_smaller}")
_rebuild_header_consumer(discovery)
file(SHA256 "${_edited}" _after)
if(EXISTS "${_removed}" OR NOT _before STREQUAL _after)
  message(FATAL_ERROR "Expected only the unmodified obsolete registration to be removed.")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env} "${_xmake}" clean -P . -F xmake.lua discovery
  WORKING_DIRECTORY "${_project_dir}" COMMAND_ERROR_IS_FATAL ANY)
if(EXISTS "${_cache_dirs}" OR EXISTS "${_discovery_dir}/tu_0000_header_only_cases.header_registration.gentest.cpp"
    OR EXISTS "${_discovery_dir}/discovery.artifact_manifest.json" OR NOT EXISTS "${_edited}")
  message(FATAL_ERROR "Xmake clean should remove only the active outputs and discovery cache.")
endif()
file(WRITE "${_project_dir}/xmake.lua" "${_project}")

_rebuild_header_consumer(uncached)
if(NOT _rebuild_log MATCHES "--header-registration-output" OR _rebuild_log MATCHES "--incremental")
  message(FATAL_ERROR "Xmake ignored the discovery opt-out.\n${_rebuild_log}")
endif()

# Reuse the configured workspace and runtime across all seven rebuilds.
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
  file(TOUCH "${_project_dir}/.gentest-lifecycle-workspace")
  get_filename_component(_bin_dir "${_consumer_bin}" DIRECTORY)
  get_filename_component(_gen_dir "${_discovery_dir}" DIRECTORY)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
            "${Python3_EXECUTABLE}" "${SOURCE_DIR}/tests/scripts/check_registration_lifecycle.py"
            --xmake "${_xmake}" --binary "${_bin_dir}/probe" --generated "${_gen_dir}" xmake
    WORKING_DIRECTORY "${_project_dir}" COMMAND_ERROR_IS_FATAL ANY)
endif()

# Exercise checkout selection without rebuilding LLVM tooling in this fixture.
# A mock and its consuming suite must request exactly one host build per run.
if(UNIX)
  file(WRITE "${_project_dir}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.31)
project(host_tool NONE)
if(NOT GENTEST_BUILD_CODEGEN)
  message(FATAL_ERROR "Checkout builds must enable gentest_codegen")
endif()
file(MAKE_DIRECTORY "${CMAKE_BINARY_DIR}/tools")
add_custom_target(gentest_codegen
    COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${CMAKE_SOURCE_DIR}/launcher" "${CMAKE_BINARY_DIR}/tools/gentest_codegen"
    # Model replacement within one timestamp tick on hosts with coarse mtimes.
    COMMAND touch -t 202001010000 "${CMAKE_BINARY_DIR}/tools/gentest_codegen"
    COMMAND "${CMAKE_COMMAND}" -P "${CMAKE_SOURCE_DIR}/record.cmake")
]=])
  file(WRITE "${_project_dir}/record.cmake" [=[
file(APPEND "$ENV{BUILD_RECORD}" "built\n")
]=])
  file(WRITE "${_project_dir}/launcher" [=[#!/bin/sh
if [ "$1" = "--help" ]; then
    echo probe >> "$BUILD_RECORD.help"
fi
exec "$TEST_CODEGEN" "$@"
]=])
  file(CHMOD "${_project_dir}/launcher" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(_record "${_out_dir}/host-builds")
  list(REMOVE_ITEM _xmake_env "GENTEST_CODEGEN=${_codegen}")
  list(APPEND _xmake_env "--unset=GENTEST_CODEGEN" "TEST_CODEGEN=${_codegen}" "BUILD_RECORD=${_record}")
  foreach(_expected IN ITEMS 1 2 3)
    if(_expected EQUAL 2)
      file(APPEND "${_project_dir}/launcher" "# updated host tool\n")
    endif()
    _rebuild_header_consumer(gentest_consumer_header_xmake)
    if(_expected EQUAL 3)
      if(_rebuild_log MATCHES "--tu-out-dir")
        message(FATAL_ERROR "Unchanged checkout build repeated discovery.\n${_rebuild_log}")
      endif()
    elseif(NOT _rebuild_log MATCHES "--header-registration-output" OR NOT _rebuild_log MATCHES "--discover-mocks")
      message(FATAL_ERROR "Host tool change did not refresh both consumers.\n${_rebuild_log}")
    endif()
    # Each distinct generator gets one capability probe, even at the same mtime.
    file(STRINGS "${_record}.help" _probes)
    list(LENGTH _probes _probe_count)
    if(_expected EQUAL 1)
      set(_expected_probes 1)
    else()
      set(_expected_probes 2)
    endif()
    if(NOT _probe_count EQUAL _expected_probes)
      message(FATAL_ERROR "Expected ${_expected_probes} generator probes, observed ${_probe_count}.")
    endif()

    file(STRINGS "${_record}" _builds)
    list(LENGTH _builds _count)
    if(NOT _count EQUAL _expected)
      message(FATAL_ERROR "Expected ${_expected} host builds, observed ${_count}.\n${_rebuild_log}")
    endif()
  endforeach()
endif()
