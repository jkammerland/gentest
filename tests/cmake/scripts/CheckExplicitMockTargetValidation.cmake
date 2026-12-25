# Requires:
#  -DSOURCE_DIR=<fixture source dir>
#  -DBUILD_ROOT=<path to parent build dir>
#  -DGENTEST_SOURCE_DIR=<path to gentest source tree>
# Optional:
#  -DGENERATOR=<cmake generator name>
#  -DGENERATOR_PLATFORM=<platform>
#  -DGENERATOR_TOOLSET=<toolset>
#  -DTOOLCHAIN_FILE=<toolchain.cmake>
#  -DMAKE_PROGRAM=<path>

if(NOT DEFINED SOURCE_DIR OR "${SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckExplicitMockTargetValidation.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckExplicitMockTargetValidation.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckExplicitMockTargetValidation.cmake: GENTEST_SOURCE_DIR not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")
include("${GENTEST_SOURCE_DIR}/cmake/gentest/CodegenToolchain.cmake")

if(GENERATOR MATCHES "Ninja Multi-Config|Visual Studio|Xcode")
  gentest_skip_test("explicit mock target validation regression: explicit mock targets currently require a single-config generator")
  return()
endif()

if(NOT DEFINED TEST_GROUP OR "${TEST_GROUP}" STREQUAL "")
  set(TEST_GROUP "all")
endif()
set(_gentest_known_test_groups
  configure
  third_party_negative
  third_party_positive
  native
  native_smoke
  native_additional
  native_rejections
  native_module_rejections)
if(NOT TEST_GROUP STREQUAL "all")
  list(FIND _gentest_known_test_groups "${TEST_GROUP}" _gentest_group_index)
  if(_gentest_group_index EQUAL -1)
    message(FATAL_ERROR "Unknown explicit mock validation TEST_GROUP='${TEST_GROUP}'")
  endif()
endif()

function(_gentest_test_group_enabled out_var group)
  if(TEST_GROUP STREQUAL "all"
     OR TEST_GROUP STREQUAL "${group}"
     OR (TEST_GROUP STREQUAL "native" AND "${group}" MATCHES "^native_"))
    set(${out_var} TRUE PARENT_SCOPE)
  else()
    set(${out_var} FALSE PARENT_SCOPE)
  endif()
endfunction()

gentest_resolve_clang_fixture_compilers(_clang _clangxx)
if(NOT _clang OR NOT _clangxx)
  gentest_skip_test("explicit mock target validation regression: no usable clang/clang++ pair was provided")
  return()
endif()

set(_cmake_gen_args -G "${GENERATOR}")
if(DEFINED GENERATOR_PLATFORM AND NOT "${GENERATOR_PLATFORM}" STREQUAL "")
  list(APPEND _cmake_gen_args -A "${GENERATOR_PLATFORM}")
endif()
if(DEFINED GENERATOR_TOOLSET AND NOT "${GENERATOR_TOOLSET}" STREQUAL "")
  list(APPEND _cmake_gen_args -T "${GENERATOR_TOOLSET}")
endif()

set(_cmake_cache_args
  "-DGENTEST_SOURCE_DIR=${GENTEST_SOURCE_DIR}"
  "-DCMAKE_C_COMPILER=${_clang}"
  "-DCMAKE_CXX_COMPILER=${_clangxx}")
if(GENERATOR STREQUAL "Ninja" OR GENERATOR STREQUAL "Ninja Multi-Config")
  gentest_find_supported_ninja(_supported_ninja _supported_ninja_reason)
  if(NOT _supported_ninja)
    gentest_skip_test("explicit mock target validation regression: ${_supported_ninja_reason}")
    return()
  endif()
  list(APPEND _cmake_cache_args "-DCMAKE_MAKE_PROGRAM=${_supported_ninja}")
elseif(DEFINED MAKE_PROGRAM AND NOT "${MAKE_PROGRAM}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_MAKE_PROGRAM=${MAKE_PROGRAM}")
endif()
if(DEFINED TOOLCHAIN_FILE AND NOT "${TOOLCHAIN_FILE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()
if(DEFINED LLVM_DIR AND NOT "${LLVM_DIR}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DLLVM_DIR=${LLVM_DIR}")
endif()
if(DEFINED Clang_DIR AND NOT "${Clang_DIR}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DClang_DIR=${Clang_DIR}")
endif()
if(DEFINED PROG AND NOT "${PROG}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}")
endif()
if(DEFINED BUILD_TYPE AND NOT "${BUILD_TYPE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}")
endif()
gentest_append_public_modules_cache_arg(_cmake_cache_args)
gentest_find_clang_scan_deps(_clang_scan_deps "${_clangxx}")
if(NOT "${_clang_scan_deps}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_clang_scan_deps}")
endif()
gentest_append_host_apple_sysroot(_cmake_cache_args)
include("${CMAKE_CURRENT_LIST_DIR}/FixturePrefixContext.cmake")
gentest_fixture_prefix_cache_args(_prefix_cache_args _cmake_cache_args)
list(APPEND _cmake_cache_args ${_prefix_cache_args})

function(_gentest_case_dirs test_case out_work_dir out_src_dir out_build_dir)
  if(CMAKE_HOST_WIN32)
    string(MD5 _case_hash "${test_case}")
    string(SUBSTRING "${_case_hash}" 0 12 _case_hash)
    set(_work_dir "${BUILD_ROOT}/c_${_case_hash}")
  else()
    set(_work_dir "${BUILD_ROOT}/${test_case}")
  endif()
  set(_src_dir "${_work_dir}/src")
  set(_build_dir "${_work_dir}/build")
  set(${out_work_dir} "${_work_dir}" PARENT_SCOPE)
  set(${out_src_dir} "${_src_dir}" PARENT_SCOPE)
  set(${out_build_dir} "${_build_dir}" PARENT_SCOPE)
endfunction()

function(_gentest_expect_configure_failure test_case expected_substring)
  _gentest_case_dirs("${test_case}" _work_dir _src_dir _build_dir)
  file(REMOVE_RECURSE "${_work_dir}")
  file(MAKE_DIRECTORY "${_work_dir}")
  file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")

  execute_process(
    COMMAND
      "${CMAKE_COMMAND}"
      ${_cmake_gen_args}
      -S "${_src_dir}"
      -B "${_build_dir}"
      ${_cmake_cache_args}
      "-DTEST_CASE=${test_case}"
      ${ARGN}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(_rc EQUAL 0)
    message(FATAL_ERROR
      "Expected configure failure for TEST_CASE='${test_case}', but configure succeeded.\n"
      "--- stdout ---\n${_out}\n--- stderr ---\n${_err}")
  endif()

  # CMake wraps long diagnostics, so compare with whitespace runs collapsed.
  string(REGEX REPLACE "[ \t\r\n]+" " " _all "${_out}\n${_err}")
  string(FIND "${_all}" "${expected_substring}" _match_pos)
  if(_match_pos EQUAL -1)
    message(FATAL_ERROR
      "Configure for TEST_CASE='${test_case}' failed, but missing expected substring '${expected_substring}'.\n"
      "--- stdout ---\n${_out}\n--- stderr ---\n${_err}")
  endif()
endfunction()

function(_gentest_expect_build_failure test_case expected_substring)
  _gentest_case_dirs("${test_case}" _work_dir _src_dir _build_dir)
  file(REMOVE_RECURSE "${_work_dir}")
  file(MAKE_DIRECTORY "${_work_dir}")
  file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")

  execute_process(
    COMMAND
      "${CMAKE_COMMAND}"
      ${_cmake_gen_args}
      -S "${_src_dir}"
      -B "${_build_dir}"
      ${_cmake_cache_args}
      "-DTEST_CASE=${test_case}"
    RESULT_VARIABLE _configure_rc
    OUTPUT_VARIABLE _configure_out
    ERROR_VARIABLE _configure_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(NOT _configure_rc EQUAL 0)
    message(FATAL_ERROR
      "Expected configure success for TEST_CASE='${test_case}', but configure failed.\n"
      "--- stdout ---\n${_configure_out}\n--- stderr ---\n${_configure_err}")
  endif()

  # Most rejections are gentest_codegen diagnostics, so build only the
  # fixture's codegen steps; the runtime and fmt are not needed to reach them.
  # A third argument names the target whose sources must not compile.
  set(_build_target explicit_validation_codegen)
  if(ARGC GREATER 2)
    set(_build_target "${ARGV2}")
  endif()
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${_build_dir}" --target "${_build_target}"
    RESULT_VARIABLE _build_rc
    OUTPUT_VARIABLE _build_out
    ERROR_VARIABLE _build_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(_build_rc EQUAL 0)
    message(FATAL_ERROR
      "Expected build failure for TEST_CASE='${test_case}', but build succeeded.\n"
      "--- stdout ---\n${_build_out}\n--- stderr ---\n${_build_err}")
  endif()

  set(_all "${_build_out}\n${_build_err}")
  string(FIND "${_all}" "${expected_substring}" _match_pos)
  if(_match_pos EQUAL -1)
    message(FATAL_ERROR
      "Build for TEST_CASE='${test_case}' failed, but missing expected substring '${expected_substring}'.\n"
      "--- stdout ---\n${_build_out}\n--- stderr ---\n${_build_err}")
  endif()
endfunction()

function(_gentest_expect_configure_success test_case out_build_dir)
  _gentest_case_dirs("${test_case}" _work_dir _src_dir _build_dir)
  file(REMOVE_RECURSE "${_work_dir}")
  file(MAKE_DIRECTORY "${_work_dir}")
  file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")

  gentest_prepare_fixture_command(_configure_command COMMAND
    "${CMAKE_COMMAND}" ${_cmake_gen_args} -S "${_src_dir}" -B "${_build_dir}"
    ${_cmake_cache_args} "-DTEST_CASE=${test_case}")
  execute_process(
    COMMAND ${_configure_command}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR
      "Expected configure success for TEST_CASE='${test_case}', but configure failed.\n"
      "--- stdout ---\n${_out}\n--- stderr ---\n${_err}")
  endif()

  set(${out_build_dir} "${_build_dir}" PARENT_SCOPE)
endfunction()

function(_gentest_expect_build_success build_dir target_name)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${build_dir}" --target "${target_name}"
    RESULT_VARIABLE _build_rc
    OUTPUT_VARIABLE _build_out
    ERROR_VARIABLE _build_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(NOT _build_rc EQUAL 0)
    message(FATAL_ERROR
      "Expected build success for target '${target_name}', but build failed.\n"
      "--- stdout ---\n${_build_out}\n--- stderr ---\n${_build_err}")
  endif()

  # Further arguments are warnings that the build must print.
  foreach(_warning IN LISTS ARGN)
    string(FIND "${_build_out}\n${_build_err}" "${_warning}" _match_pos)
    if(_match_pos EQUAL -1)
      message(FATAL_ERROR
        "Build of target '${target_name}' did not print '${_warning}'.\n"
        "--- stdout ---\n${_build_out}\n--- stderr ---\n${_build_err}")
    endif()
  endforeach()
endfunction()

function(_gentest_expect_run_success build_dir executable_name)
  gentest_fixture_program_command(_run_command "${build_dir}/${executable_name}${CMAKE_EXECUTABLE_SUFFIX}")
  execute_process(
    COMMAND ${_run_command}
    RESULT_VARIABLE _run_rc
    OUTPUT_VARIABLE _run_out
    ERROR_VARIABLE _run_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)

  if(NOT _run_rc EQUAL 0)
    message(FATAL_ERROR
      "Expected run success for '${executable_name}', but it failed.\n"
      "--- stdout ---\n${_run_out}\n--- stderr ---\n${_run_err}")
  endif()
endfunction()

function(_gentest_expect_file_contains file expected_substring)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "Expected file does not exist: ${file}")
  endif()
  file(READ "${file}" _content)
  string(FIND "${_content}" "${expected_substring}" _match_pos)
  if(_match_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected file '${file}' to contain '${expected_substring}'.\n"
      "--- content ---\n${_content}")
  endif()
endfunction()

function(_gentest_expect_file_excludes file forbidden_substring)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "Expected file does not exist: ${file}")
  endif()
  file(READ "${file}" _content)
  string(FIND "${_content}" "${forbidden_substring}" _match_pos)
  if(NOT _match_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected file '${file}' to exclude '${forbidden_substring}'.\n"
      "--- content ---\n${_content}")
  endif()
endfunction()

function(_gentest_expect_file_ordered file)
  if(NOT EXISTS "${file}")
    message(FATAL_ERROR "Expected file does not exist: ${file}")
  endif()
  file(READ "${file}" _content)
  set(_previous_pos -1)
  foreach(_expected IN LISTS ARGN)
    string(FIND "${_content}" "${_expected}" _current_pos)
    if(_current_pos EQUAL -1)
      message(FATAL_ERROR
        "Expected file '${file}' to contain '${_expected}'.\n"
        "--- content ---\n${_content}")
    endif()
    if(_current_pos LESS_EQUAL _previous_pos)
      message(FATAL_ERROR
        "Expected file '${file}' to contain ordered entries, but '${_expected}' was out of order.\n"
        "--- content ---\n${_content}")
    endif()
    set(_previous_pos "${_current_pos}")
  endforeach()
endfunction()

function(_gentest_expect_single_glob out_file pattern)
  file(GLOB _matches "${pattern}")
  list(LENGTH _matches _match_count)
  if(NOT _match_count EQUAL 1)
    message(FATAL_ERROR
      "Expected exactly one file matching '${pattern}', got ${_match_count}.\n"
      "Matches: ${_matches}")
  endif()
  list(GET _matches 0 _match)
  set(${out_file} "${_match}" PARENT_SCOPE)
endfunction()

_gentest_test_group_enabled(_run_configure configure)
if(_run_configure)
_gentest_expect_configure_failure("duplicate_output_dir" "Each explicit mock target must")
_gentest_expect_configure_failure("header_module_name" "MODULE_NAME is not")
_gentest_expect_configure_failure("module_header_name" "HEADER_NAME is only")
_gentest_expect_configure_failure("mixed_surface_defs" "mixed header and module")
_gentest_expect_configure_failure("absolute_header_name" "Absolute HEADER_NAME values")
_gentest_expect_configure_failure("escaped_header_name" "stay within OUTPUT_DIR")
_gentest_expect_configure_failure("reserved_header_name" "reserved generated output")
_gentest_expect_configure_failure("defs_named_header_name" "has the same include path as DEFS file")
# DEFS include paths: two targets of one consumer must not spell different
# files alike, and a base directory is named or derived, never guessed.
_gentest_expect_configure_failure("defs_include_collision" "which both include a DEFS file as <defs.hpp>")
_gentest_expect_configure_failure("defs_include_collision" "which both include a DEFS file as <defs.hpp>"
  "-DTEST_COLLISION_LINK=attach_codegen")
_gentest_expect_configure_failure("defs_same_include_in_target" "would both be included as <defs.hpp>")
_gentest_expect_configure_failure("defs_outside_default_base_dirs" "Pass BASE_DIRS")
_gentest_expect_configure_failure("defs_outside_base_dirs" "is not inside any BASE_DIRS entry")
_gentest_expect_configure_failure("nested_base_dirs" "Base directories must not contain each other")
_gentest_expect_configure_failure("filesystem_root_base_dir" "is a filesystem root")
_gentest_expect_configure_failure("defs_in_nested_source_and_binary_dirs" "naming separate directories")
_gentest_expect_configure_failure("generator_expression_defs" "generator-expression")
_gentest_expect_configure_failure("generator_expression_output_dir" "OUTPUT_DIR")
# DEFS are not copied, so link-library include roots are never walked at
# configure time and any generator expression is accepted.
_gentest_expect_configure_success("genex_include_root" _genex_include_root_build_dir)
_gentest_expect_configure_failure("invalid_mock_backend" "BACKEND must be one of")
_gentest_expect_configure_failure("third_party_module_backend" "supports header DEFS only")
_gentest_expect_configure_success("third_party_header_backend_surface" _third_party_header_backend_build_dir)
set(_third_party_public_header "${_third_party_header_backend_build_dir}/generated/public/fixture_validation.hpp")
_gentest_expect_file_excludes("${_third_party_public_header}" "#define GENTEST_NO_AUTO_MOCK_INCLUDE 1")
_gentest_expect_file_excludes("${_third_party_public_header}" "#define GENTEST_NO_EXPECT_CALL_MACROS 1")
_gentest_expect_file_excludes("${_third_party_public_header}" "#include \"gentest/mock_fwd.h\"")
_gentest_expect_file_excludes("${_third_party_public_header}" "#include \"gentest/mock.h\"")
_gentest_expect_file_excludes("${_third_party_public_header}" "#undef GENTEST_NO_EXPECT_CALL_MACROS")
_gentest_expect_file_excludes("${_third_party_public_header}" "#undef GENTEST_NO_AUTO_MOCK_INCLUDE")
_gentest_expect_build_success("${_third_party_header_backend_build_dir}" "explicit_validation_third_party_consumer")
_gentest_make_codegen_target_id("explicit_validation_third_party_header_backend" _third_party_header_backend_id)
set(_third_party_domain_header
  "${_third_party_header_backend_build_dir}/generated/${_third_party_header_backend_id}_mock_registry__domain_0000_header.hpp")
_gentest_expect_file_contains("${_third_party_domain_header}" "namespace fixture {\nnamespace validation {\nnamespace mocks {\n")
_gentest_expect_file_contains("${_third_party_domain_header}"
  "struct ThirdPartyServiceMock final : public ::fixture::validation::ThirdPartyService")
_gentest_expect_file_excludes("${_third_party_domain_header}" "#include \"gentest/mock_fwd.h\"")
_gentest_expect_file_excludes("${_third_party_domain_header}" "#include \"gentest/mock.h\"")
_gentest_expect_file_excludes("${_third_party_domain_header}" "namespace gentest")
_gentest_expect_file_excludes("${_third_party_domain_header}" "struct mock<")
_gentest_expect_configure_success("third_party_overload_order_surface" _third_party_overload_order_build_dir)
_gentest_expect_build_success("${_third_party_overload_order_build_dir}" "explicit_validation_third_party_overload_order_consumer")
_gentest_make_codegen_target_id("explicit_validation_third_party_overload_order" _third_party_overload_order_id)
set(_third_party_overload_order_header
  "${_third_party_overload_order_build_dir}/generated/${_third_party_overload_order_id}_mock_registry__domain_0000_header.hpp")
_gentest_expect_file_ordered("${_third_party_overload_order_header}"
  "using MockArg0_0_ = double"
  "using MockArg1_0_ = float"
  "using MockArg2_0_ = int"
  "using MockArg3_0_ = long")
_gentest_expect_configure_success("third_party_defs_include_mock_h" _third_party_defs_include_mock_h_build_dir)
_gentest_expect_build_success("${_third_party_defs_include_mock_h_build_dir}" "explicit_validation_third_party_consumer")
# Third-party public headers never include DEFS, so the authored include of
# gentest/mock.h stays inside the mock target and is not rewritten or copied.
if(EXISTS "${_third_party_defs_include_mock_h_build_dir}/generated/defs")
  message(FATAL_ERROR "Third-party explicit mock DEFS must not be copied")
endif()
# gentest/mock.h needs fmt and the gentest runtime, which third-party mock
# targets do not link; the DEFS wrapper reduces it to the forward header.
file(GLOB _third_party_defs_include_mock_h_wrappers "${_third_party_defs_include_mock_h_build_dir}/generated/*_defs.cpp")
if(NOT _third_party_defs_include_mock_h_wrappers)
  message(FATAL_ERROR "Missing third-party explicit mock DEFS wrapper")
endif()
foreach(_wrapper IN LISTS _third_party_defs_include_mock_h_wrappers)
  _gentest_expect_file_contains("${_wrapper}" "#define GENTEST_MOCK_FORWARD_ONLY 1")
  _gentest_expect_file_contains("${_wrapper}" "#undef GENTEST_MOCK_FORWARD_ONLY")
endforeach()
endif()

_gentest_test_group_enabled(_run_third_party_negative third_party_negative)
if(_run_third_party_negative)
_gentest_expect_build_failure("third_party_same_file_defs_rejected"
  "third-party mock targets must be declared in a header separate from the mocked target definition")
_gentest_expect_build_failure("third_party_nested_target_rejected"
  "gmock mock backend does not support nested target types")
_gentest_expect_build_failure("third_party_template_target_rejected"
  "gmock mock backend does not support template-specialized target types")
_gentest_expect_build_failure("third_party_variadic_method_rejected"
  "gentest::mock does not support C-style variadic methods")
_gentest_expect_build_failure("third_party_conversion_operator_rejected"
  "gentest::mock does not support conversion operators")
_gentest_expect_build_failure("third_party_overloaded_operator_rejected"
  "gmock mock backend does not support operator mocks")
_gentest_expect_build_failure("third_party_static_method_rejected"
  "gmock mock backend does not support static methods")
_gentest_expect_build_failure("third_party_member_template_rejected"
  "gmock mock backend does not support member function templates")
_gentest_expect_build_failure("third_party_volatile_method_rejected"
  "gentest::mock does not support volatile-qualified methods")
_gentest_expect_build_failure("third_party_final_target_rejected"
  "gentest::mock cannot mock a final class")
_gentest_expect_build_failure("third_party_private_pure_rejected"
  "gentest::mock cannot mock private pure virtual methods")
_gentest_expect_build_failure("third_party_inherited_private_pure_rejected"
  "gentest::mock cannot mock private pure virtual methods")
_gentest_expect_build_failure("third_party_default_overload_conflict_rejected"
  "default-argument overload for fixture::validation::DefaultOverloadConflictService::compute would collide")
endif()

_gentest_test_group_enabled(_run_third_party_positive third_party_positive)
if(_run_third_party_positive)
_gentest_expect_configure_success("third_party_final_method_surface" _third_party_final_method_build_dir)
_gentest_expect_build_success("${_third_party_final_method_build_dir}" "explicit_validation_third_party_final_method_consumer")
_gentest_expect_run_success("${_third_party_final_method_build_dir}" "explicit_validation_third_party_final_method_consumer")
_gentest_expect_configure_success("third_party_inherited_public_pure_surface" _third_party_inherited_public_pure_build_dir)
_gentest_expect_build_success("${_third_party_inherited_public_pure_build_dir}"
  "explicit_validation_third_party_inherited_public_pure_consumer")
_gentest_expect_configure_success("third_party_method_default_args_surface" _third_party_method_default_args_build_dir)
_gentest_expect_build_success("${_third_party_method_default_args_build_dir}" "explicit_validation_third_party_method_default_args_consumer")
_gentest_expect_run_success("${_third_party_method_default_args_build_dir}" "explicit_validation_third_party_method_default_args_consumer")
_gentest_expect_configure_success("third_party_noexcept_default_args_surface" _third_party_noexcept_default_args_build_dir)
_gentest_expect_build_success("${_third_party_noexcept_default_args_build_dir}"
  "explicit_validation_third_party_noexcept_default_args_consumer")
_gentest_expect_run_success("${_third_party_noexcept_default_args_build_dir}"
  "explicit_validation_third_party_noexcept_default_args_consumer")
_gentest_expect_configure_success("third_party_default_arg_type_context_surface" _third_party_default_arg_type_context_build_dir)
_gentest_expect_build_success("${_third_party_default_arg_type_context_build_dir}"
  "explicit_validation_third_party_default_arg_type_context_consumer")
_gentest_expect_run_success("${_third_party_default_arg_type_context_build_dir}"
  "explicit_validation_third_party_default_arg_type_context_consumer")
_gentest_expect_configure_success("third_party_overload_hiding_surface" _third_party_overload_hiding_build_dir)
_gentest_expect_build_success("${_third_party_overload_hiding_build_dir}" "explicit_validation_third_party_overload_hiding_consumer")
_gentest_expect_run_success("${_third_party_overload_hiding_build_dir}" "explicit_validation_third_party_overload_hiding_consumer")
_gentest_make_codegen_target_id("explicit_validation_third_party_overload_hiding" _third_party_overload_hiding_id)
set(_third_party_overload_hiding_anchor
  "${_third_party_overload_hiding_build_dir}/generated/${_third_party_overload_hiding_id}_anchor.cpp")
_gentest_expect_file_excludes("${_third_party_overload_hiding_anchor}" "namespace gentest::detail")
_gentest_expect_configure_success("third_party_ctor_default_args_surface" _third_party_ctor_default_args_build_dir)
_gentest_expect_build_success("${_third_party_ctor_default_args_build_dir}" "explicit_validation_third_party_ctor_default_args_consumer")
_gentest_expect_run_success("${_third_party_ctor_default_args_build_dir}" "explicit_validation_third_party_ctor_default_args_consumer")
endif()

_gentest_test_group_enabled(_run_native_smoke native_smoke)
if(_run_native_smoke)
_gentest_expect_configure_success("native_default_args_surface" _native_default_args_build_dir)
_gentest_expect_build_success("${_native_default_args_build_dir}" "explicit_validation_native_default_args_consumer")
_gentest_expect_run_success("${_native_default_args_build_dir}" "explicit_validation_native_default_args_consumer")
_gentest_expect_configure_success("native_inherited_concrete_surface" _native_inherited_concrete_build_dir)
_gentest_expect_build_success("${_native_inherited_concrete_build_dir}" "explicit_validation_native_inherited_concrete_consumer")
_gentest_expect_run_success("${_native_inherited_concrete_build_dir}" "explicit_validation_native_inherited_concrete_consumer")
_gentest_expect_configure_success("native_generic_alias_template_surface" _native_generic_alias_template_build_dir)
_gentest_expect_build_success("${_native_generic_alias_template_build_dir}" "explicit_validation_native_generic_alias_consumer")
_gentest_expect_run_success("${_native_generic_alias_template_build_dir}" "explicit_validation_native_generic_alias_consumer")
endif()

_gentest_test_group_enabled(_run_native_rejections native_rejections)
if(_run_native_rejections)
_gentest_expect_build_failure("native_conversion_operator_rejected"
  "gentest::mock does not support conversion operators")
_gentest_expect_build_failure("native_variadic_method_rejected"
  "gentest::mock does not support C-style variadic methods")
_gentest_expect_build_failure("native_volatile_method_rejected"
  "gentest::mock does not support volatile-qualified methods")
_gentest_expect_build_failure("native_pure_assignment_rejected"
  "gentest::mock does not support pure virtual assignment operators")
_gentest_expect_build_failure("native_deleted_default_ctor_rejected"
  "target has no accessible constructors")
_gentest_expect_build_failure("native_final_pure_method_rejected"
  "gentest::mock cannot mock final pure virtual methods")
_gentest_expect_build_failure("native_private_type_rejected"
  "cannot mock the pure virtual method fixture::validation::PrivateTypeService::unlock, because the generated code cannot name every type in its signature")
_gentest_expect_build_failure("native_unrelated_return_types_rejected"
  "because their return types are unrelated")
_gentest_expect_build_failure("native_unintercepted_method_rejected"
  "gentest::mock<T> does not intercept this method"
  explicit_validation_native_unintercepted_method_consumer)
_gentest_expect_build_failure("native_deprecated_method_reported"
  "'append' is deprecated"
  explicit_validation_native_deprecated_method_consumer)
_gentest_expect_build_failure("native_const_record_ctor_rejected"
  "target has no accessible constructors")
endif()

_gentest_test_group_enabled(_run_native_additional native_additional)
if(_run_native_additional)
_gentest_expect_configure_success("native_ignored_unsupported_surface" _native_ignored_unsupported_build_dir)
_gentest_expect_build_success("${_native_ignored_unsupported_build_dir}" "explicit_validation_native_ignored_unsupported_consumer"
  "omits fixture::validation::IgnoredUnsupportedService::doubled, because its return type is deduced from its body"
  "omits fixture::validation::IgnoredUnsupportedService::unlock, because the generated code cannot name every type in its signature")
_gentest_expect_run_success("${_native_ignored_unsupported_build_dir}" "explicit_validation_native_ignored_unsupported_consumer")
_gentest_expect_configure_success("native_inherited_final_surface" _native_inherited_final_build_dir)
_gentest_expect_build_success("${_native_inherited_final_build_dir}" "explicit_validation_native_inherited_final_consumer")
_gentest_expect_run_success("${_native_inherited_final_build_dir}" "explicit_validation_native_inherited_final_consumer")
_gentest_expect_configure_success("native_default_arg_namespace_surface" _native_default_arg_namespace_build_dir)
_gentest_expect_build_success("${_native_default_arg_namespace_build_dir}" "explicit_validation_native_default_arg_namespace_consumer")
_gentest_expect_run_success("${_native_default_arg_namespace_build_dir}" "explicit_validation_native_default_arg_namespace_consumer")
_gentest_expect_configure_success("native_default_arg_type_surface" _native_default_arg_type_build_dir)
_gentest_expect_build_success("${_native_default_arg_type_build_dir}" "explicit_validation_native_default_arg_type_consumer"
  "warning: the mock of fixture::validation::PrivateDefaultArgService::value has no default argument for 'second'"
  "warning: the mock of fixture::validation::UnrepeatableDefaultArgService<fixture::validation::DefaultArgToken>::label has no default argument for 'label'"
  "warning: the mock of fixture::validation::UnrepeatableDefaultArgService<fixture::validation::DefaultArgToken>::field has no default argument for 'member'"
  "warning: the mock of fixture::validation::UnrepeatableDefaultArgService<fixture::validation::DefaultArgToken>::construct has no default argument for 'value'"
  "warning: the mock of fixture::validation::UnrepeatableDefaultArgService<fixture::validation::DefaultArgToken>::lookup has no default argument for 'limit'")
_gentest_expect_run_success("${_native_default_arg_type_build_dir}" "explicit_validation_native_default_arg_type_consumer")
_gentest_expect_configure_success("native_ambiguous_zero_arg_ctor_surface" _native_ambiguous_zero_arg_ctor_build_dir)
_gentest_expect_build_success("${_native_ambiguous_zero_arg_ctor_build_dir}" "explicit_validation_native_ambiguous_zero_arg_ctor_consumer")
_gentest_expect_run_success("${_native_ambiguous_zero_arg_ctor_build_dir}" "explicit_validation_native_ambiguous_zero_arg_ctor_consumer")
endif()

_gentest_test_group_enabled(_run_native_module_rejections native_module_rejections)
if(_run_native_module_rejections)
_gentest_expect_build_failure("missing_named_module" "is not a named module source")
_gentest_expect_build_failure("provider_only_module" "has no named-module mocks to re-export")
_gentest_expect_build_failure("implementation_unit_module" "module implementation unit")
_gentest_expect_build_failure("partition_module" "declares module partition")
_gentest_expect_configure_failure("missing_module_name" "MODULE_NAME is")
_gentest_expect_build_failure("nested_module_class_scope" "named-module mock targets must be declared at namespace scope")
_gentest_expect_build_failure("module_purview_header" "named-module mocks need the target defined in the module interface unit itself")
endif()
