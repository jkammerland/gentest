if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckClangTidyArgumentsMaterialization.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT)
  message(FATAL_ERROR "CheckClangTidyArgumentsMaterialization.cmake: BUILD_ROOT not set")
endif()

if(WIN32)
  message("GENTEST_SKIP_TEST: clang-tidy arguments materialization smoke uses POSIX shell wrappers")
  return()
endif()

find_program(_bash_program NAMES bash)
if(NOT _bash_program)
  message("GENTEST_SKIP_TEST: bash is required for the clang-tidy arguments materialization smoke")
  return()
endif()

include("${SOURCE_DIR}/tests/cmake/scripts/CheckFixtureWriteHelpers.cmake")

file(READ "${SOURCE_DIR}/scripts/llvm_toolchain.json" _llvm_policy)
string(JSON _llvm_major GET "${_llvm_policy}" major)

set(_work_dir "${BUILD_ROOT}/clang_tidy_arguments_materialization")
file(REMOVE_RECURSE "${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")
file(CREATE_LINK "${SOURCE_DIR}/tests" "${_work_dir}/tests" SYMBOLIC)

set(_build_dir "${_work_dir}/build")
set(_generated_dir "${_build_dir}/tests/generated/mock_surface")
set(_generated_public_dir "${_generated_dir}/public")
set(_fake_bin_dir "${_work_dir}/fake_bin")
set(_cmake_log "${_work_dir}/cmake_build.log")
set(_tidy_log "${_work_dir}/clang_tidy.log")
set(_fake_cmake "${_fake_bin_dir}/cmake")
set(_fake_tidy "${_fake_bin_dir}/fake-clang-tidy")
file(MAKE_DIRECTORY "${_build_dir}" "${_generated_public_dir}" "${_fake_bin_dir}")

gentest_fixture_write_file(
  "${_fake_cmake}"
  "#!/bin/sh\n"
  "mkdir -p '${_generated_public_dir}'\n"
  "printf '%s\\n' '// materialized by fake cmake' > '${_generated_public_dir}/gentest_header_suite_mocks.hpp'\n"
  "printf '%s\\n' \"$@\" >> '${_cmake_log}'\n"
  "exit 0\n")
gentest_fixture_write_file(
  "${_fake_tidy}"
  "#!/bin/sh\n"
  "if [ \"$1\" = --version ]; then printf 'LLVM version ${_llvm_major}.0.0\\n'; exit 0; fi\n"
  "if [ ! -f '${_generated_public_dir}/gentest_header_suite_mocks.hpp' ]; then\n"
  "  echo 'missing materialized generated surface' >&2\n"
  "  exit 3\n"
  "fi\n"
  "printf '%s\\n' \"$@\" >> '${_tidy_log}'\n"
  # Linux limits one argument to 128 KiB, so no argument may grow with the repository.
  "for arg in \"$@\"; do\n"
  "  if [ \"\${#arg}\" -gt 16384 ]; then echo 'oversized clang-tidy argument' >&2; exit 4; fi\n"
  "  case \"$arg\" in @*) cat \"\${arg#@}\" >> '${_tidy_log}' ;; esac\n"
  "done\n"
  "exit 0\n")
file(CHMOD "${_fake_cmake}" "${_fake_tidy}"
  PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

set(_generated_source "${_generated_dir}/tu_0000_cases.gentest.cpp")
gentest_fixture_write_file("${_generated_source}" "// generated registration\n")

set(_authored_source "${SOURCE_DIR}/tests/failing/cases.cpp")
gentest_fixture_make_compdb_entry(
  _authored_entry
  DIRECTORY "${_build_dir}"
  FILE "${_authored_source}"
  ARGUMENTS
    clang++
    -c "${_authored_source}"
    -o "${_build_dir}/tests/CMakeFiles/gentest_failing_tests.dir/failing/cases.cpp.o")

gentest_fixture_make_compdb_entry(
  _generated_entry
  DIRECTORY "${_build_dir}"
  FILE "${_generated_source}"
  ARGUMENTS
    clang++
    -I"${_generated_public_dir}"
    -c "${_generated_source}"
    -o "${_build_dir}/tests/CMakeFiles/gentest_header_suite_mocks.dir/generated/mock_surface/tu_0000_cases.gentest.cpp.o")
gentest_fixture_write_compdb("${_build_dir}/compile_commands.json" "${_authored_entry}" "${_generated_entry}")

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env
    "PATH=${_fake_bin_dir}:$ENV{PATH}"
    "CLANG_TIDY_BIN=${_fake_tidy}"
    "CLANG_TIDY_JOBS=1"
    "${_bash_program}" "${SOURCE_DIR}/scripts/check_clang_tidy.sh" "${_build_dir}" check
  WORKING_DIRECTORY "${SOURCE_DIR}"
  RESULT_VARIABLE _tidy_rc
  OUTPUT_VARIABLE _tidy_out
  ERROR_VARIABLE _tidy_err)
if(NOT _tidy_rc EQUAL 0)
  message(FATAL_ERROR
    "check_clang_tidy.sh arguments materialization smoke failed.\n"
    "stdout:\n${_tidy_out}\n"
    "stderr:\n${_tidy_err}")
endif()

if(NOT EXISTS "${_cmake_log}")
  message(FATAL_ERROR "Expected fake cmake build log was not created: ${_cmake_log}")
endif()

file(READ "${_cmake_log}" _cmake_log_text)
string(FIND "${_cmake_log_text}" "--target" _target_flag_pos)
string(FIND "${_cmake_log_text}" "gentest_header_suite_mocks" _generated_target_pos)
if(_target_flag_pos EQUAL -1 OR _generated_target_pos EQUAL -1)
  message(FATAL_ERROR
    "check_clang_tidy.sh did not request the generated target recovered from an arguments-only compile database entry.\n"
    "Captured cmake --build args:\n${_cmake_log_text}\n"
    "stdout:\n${_tidy_out}\n"
    "stderr:\n${_tidy_err}")
endif()

if(NOT EXISTS "${_tidy_log}")
  message(FATAL_ERROR "Expected fake clang-tidy invocation log was not created: ${_tidy_log}")
endif()

file(READ "${_tidy_log}" _tidy_log_text)
string(FIND "${_tidy_log_text}" "${SOURCE_DIR}/tests/failing/cases.cpp" _authored_repo_source_pos)
if(_authored_repo_source_pos EQUAL -1)
  message(FATAL_ERROR
    "check_clang_tidy.sh did not invoke clang-tidy on the direct authored compile command after materializing the generated target.\n"
    "Captured clang-tidy args:\n${_tidy_log_text}")
endif()
string(FIND "${_tidy_log_text}" "--line-filter=" _line_filter_pos)
string(FIND "${_tidy_log_text}" "${SOURCE_DIR}/include/gentest/test.h" _filtered_header_pos)
if(_line_filter_pos EQUAL -1 OR _filtered_header_pos EQUAL -1)
  message(FATAL_ERROR "check_clang_tidy.sh did not pass a line filter that covers the repository headers.")
endif()
string(FIND "${_tidy_log_text}" "${_generated_source}" _generated_source_pos)
if(NOT _generated_source_pos EQUAL -1)
  message(FATAL_ERROR "check_clang_tidy.sh passed a generated registration source to clang-tidy.\n${_tidy_log_text}")
endif()

# The gate must not report success when it could not determine what to lint.
function(_gentest_expect_tidy_gate_failure label compdb_text expected_stderr)
  set(_gate_build_dir "${_work_dir}/${label}")
  file(MAKE_DIRECTORY "${_gate_build_dir}")
  file(WRITE "${_gate_build_dir}/compile_commands.json" "${compdb_text}")
  file(REMOVE "${_tidy_log}")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -E env
      "PATH=${_fake_bin_dir}:$ENV{PATH}"
      "CLANG_TIDY_BIN=${_fake_tidy}"
      "CLANG_TIDY_JOBS=1"
      "${_bash_program}" "${SOURCE_DIR}/scripts/check_clang_tidy.sh" "${_gate_build_dir}" check
    WORKING_DIRECTORY "${SOURCE_DIR}"
    RESULT_VARIABLE _gate_rc
    OUTPUT_VARIABLE _gate_out
    ERROR_VARIABLE _gate_err)
  if(_gate_rc EQUAL 0)
    message(FATAL_ERROR
      "check_clang_tidy.sh must fail for ${label}, but it exited 0.\n"
      "stdout:\n${_gate_out}\n"
      "stderr:\n${_gate_err}")
  endif()
  string(FIND "${_gate_err}" "${expected_stderr}" _gate_message_pos)
  if(_gate_message_pos EQUAL -1)
    message(FATAL_ERROR
      "check_clang_tidy.sh failed for ${label} without the expected diagnostic '${expected_stderr}'.\n"
      "stdout:\n${_gate_out}\n"
      "stderr:\n${_gate_err}")
  endif()
  if(EXISTS "${_tidy_log}")
    message(FATAL_ERROR "check_clang_tidy.sh ran clang-tidy for ${label}.")
  endif()
  file(GLOB _gate_leftovers "${_gate_build_dir}/clang-tidy.*")
  if(_gate_leftovers)
    message(FATAL_ERROR "check_clang_tidy.sh left temporary files behind for ${label}: ${_gate_leftovers}")
  endif()
endfunction()

_gentest_expect_tidy_gate_failure(empty_compile_database "[]\n" "No clang-tidy translation units found")
# Python fails while reading this one; its exit status must reach the gate.
_gentest_expect_tidy_gate_failure(unreadable_compile_database "{ not json\n" "JSONDecodeError")
