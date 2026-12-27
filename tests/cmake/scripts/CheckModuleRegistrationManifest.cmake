# Requires:
#  -DSOURCE_DIR=<fixture source dir>
#  -DBUILD_ROOT=<path to parent build dir>
#  -DGENTEST_SOURCE_DIR=<path to gentest source tree>
#  -DGENERATOR=<cmake generator name>
# Optional:
#  -DGENERATOR_PLATFORM=<platform>
#  -DGENERATOR_TOOLSET=<toolset>
#  -DTOOLCHAIN_FILE=<toolchain.cmake>
#  -DMAKE_PROGRAM=<path>
#  -DC_COMPILER=<path>
#  -DCXX_COMPILER=<path>
#  -DBUILD_TYPE=<Debug|Release|...>

if(NOT DEFINED SOURCE_DIR OR "${SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationManifest.cmake: SOURCE_DIR not set")
endif()
if(NOT DEFINED BUILD_ROOT OR "${BUILD_ROOT}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationManifest.cmake: BUILD_ROOT not set")
endif()
if(NOT DEFINED GENERATOR OR "${GENERATOR}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationManifest.cmake: GENERATOR not set")
endif()
if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
  message(FATAL_ERROR "CheckModuleRegistrationManifest.cmake: GENTEST_SOURCE_DIR not set")
endif()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

if(NOT GENERATOR STREQUAL "Ninja" AND NOT GENERATOR STREQUAL "Ninja Multi-Config")
  gentest_skip_test("module registration manifest regression: Ninja or Ninja Multi-Config is required")
  return()
endif()

set(_build_config "")
set(_generated_dir "")
if(GENERATOR STREQUAL "Ninja Multi-Config")
  set(_build_config "Debug")
  set(_generated_dir "Debug")
endif()

set(_work_dir "${BUILD_ROOT}/module_registration_manifest")
set(_src_dir "${_work_dir}/src")
set(_build_dir "${_work_dir}/build")
set(_generated_output_dir "${_build_dir}/generated")
set(_exe_dir "${_build_dir}")
if(_generated_dir)
  string(APPEND _generated_output_dir "/${_generated_dir}")
  string(APPEND _exe_dir "/${_generated_dir}")
endif()
string(MAKE_C_IDENTIFIER "module_registration_manifest_tests" _target_id_stem)
string(SHA256 _target_id_hash "module_registration_manifest_tests")
string(SUBSTRING "${_target_id_hash}" 0 12 _target_id_hash12)
set(_target_id "${_target_id_stem}_${_target_id_hash12}")
file(REMOVE_RECURSE "${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")
file(COPY "${SOURCE_DIR}/" DESTINATION "${_src_dir}")

gentest_resolve_clang_fixture_compilers(_clang _clangxx)
if(NOT _clang OR NOT _clangxx)
  gentest_skip_test("module registration manifest regression: clang/clang++ not found")
  return()
endif()

set(_fixture_c_compiler "${_clang}")
set(_fixture_cxx_compiler "${_clangxx}")
if(GENERATOR STREQUAL "Ninja")
  gentest_probe_cxx_compiler_macros(_final_is_gnu _final_is_clang _final_gnu_major "${CXX_COMPILER}")
  if(_final_is_gnu AND NOT _final_is_clang AND NOT _final_gnu_major VERSION_LESS 16)
    set(_fixture_c_compiler "${C_COMPILER}")
    set(_fixture_cxx_compiler "${CXX_COMPILER}")
    message(STATUS "Use final GCC ${_final_gnu_major} compiler for the module registration regression")
  endif()
endif()

gentest_find_supported_ninja(_supported_ninja _supported_ninja_reason)
if(NOT _supported_ninja)
  gentest_skip_test("module registration manifest regression: ${_supported_ninja_reason}")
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
  "-DCMAKE_C_COMPILER=${_fixture_c_compiler}"
  "-DCMAKE_CXX_COMPILER=${_fixture_cxx_compiler}"
  "-DCMAKE_MAKE_PROGRAM=${_supported_ninja}")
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
if("${_fixture_cxx_compiler}" STREQUAL "${_clangxx}")
  gentest_find_clang_scan_deps(_clang_scan_deps "${_clangxx}")
  if(NOT "${_clang_scan_deps}" STREQUAL "")
    list(APPEND _cmake_cache_args "-DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${_clang_scan_deps}")
  endif()
endif()
if(NOT _build_config AND DEFINED BUILD_TYPE AND NOT "${BUILD_TYPE}" STREQUAL "")
  list(APPEND _cmake_cache_args "-DCMAKE_BUILD_TYPE=${BUILD_TYPE}")
endif()
gentest_append_public_modules_cache_arg(_cmake_cache_args)
include("${CMAKE_CURRENT_LIST_DIR}/FixturePrefixContext.cmake")
set(_prefix_config_args "")
if(_build_config)
  list(APPEND _prefix_config_args CONFIG "${_build_config}")
endif()
gentest_fixture_prefix_cache_args(_prefix_cache_args _cmake_cache_args ${_prefix_config_args})
list(APPEND _cmake_cache_args ${_prefix_cache_args})

message(STATUS "Configure module registration manifest fixture...")
gentest_check_run_or_fail(
  COMMAND
    "${CMAKE_COMMAND}"
    ${_cmake_gen_args}
    -S "${_src_dir}"
    -B "${_build_dir}"
    ${_cmake_cache_args}
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

message(STATUS "Build module registration manifest fixture...")
set(_build_config_args "")
if(_build_config)
  list(APPEND _build_config_args --config "${_build_config}")
endif()
gentest_check_run_or_fail(
  COMMAND "${CMAKE_COMMAND}" --build "${_build_dir}" ${_build_config_args} --target module_registration_manifest_tests
  WORKING_DIRECTORY "${_work_dir}"
  STRIP_TRAILING_WHITESPACE)

set(_exe "${_exe_dir}/module_registration_manifest_tests")
if(CMAKE_HOST_WIN32)
  set(_exe "${_exe}.exe")
endif()

# A default factory can terminate in an importer before the exported body runs.
set(_death_marker "${_work_dir}/death-input.marker")
gentest_fixture_program_command(_death_command "${_exe}")
execute_process(
  COMMAND ${_death_command} --include-death --run=story034_module_registration/binding/module_registration/death_input
    "--gentest-death-marker=${_death_marker}"
  RESULT_VARIABLE _death_result OUTPUT_VARIABLE _death_out ERROR_VARIABLE _death_err)
if(NOT _death_result STREQUAL "23" OR EXISTS "${_death_marker}")
  message(FATAL_ERROR "Default factory must exit before death-test body entry (status ${_death_result}).\n${_death_out}${_death_err}")
endif()

gentest_check_run_or_fail(
  COMMAND "${_exe}" --list-tests
  WORKING_DIRECTORY "${_build_dir}"
  STRIP_TRAILING_WHITESPACE
  OUTPUT_VARIABLE _list_out)
foreach(_expected_case IN ITEMS
    "module_registration/export_block"
    "module_registration/explicit_export"
    "module_registration/exported_fixture"
    "module_registration/exported_redeclaration"
    "module_registration/exported_alias_fixture"
    "module_registration/exported_alias_template_fixture"
    "module_registration/exported_enum_fixture"
    "module_registration/exported_shared_fixture_alias"
    "module_registration/builtin_fixture"
    "module_registration/exported_suite_fixture"
    "module_registration/exported_global_fixture"
    "module_registration/short_body(next_value())"
    "module_registration/exported_parameters"
    "module_registration/numeric_literals(1e-3, 42u)"
    "module_registration/qualified_template(values::template make<int>())"
    "module_registration/qualified_operator(values::operator+(values::Value{1}, values::Value{2}))"
    "module_registration/exported_template"
    "module_registration/exported_template_alias_binding"
    "module_registration/exported_async"
    "module_registration/exported_bench"
    "module_registration/exported_jitter"
    "module_registration/blocked_shared_fixture")
  string(FIND "${_list_out}" "${_expected_case}" _case_pos)
  if(_case_pos EQUAL -1)
    message(FATAL_ERROR "Expected ${_expected_case} in --list-tests output.\n${_list_out}")
  endif()
endforeach()

foreach(_case IN ITEMS
    export_block
    explicit_export
    exported_fixture
    exported_redeclaration
    exported_alias_fixture
    exported_alias_template_fixture
    exported_enum_fixture
    exported_shared_fixture_alias
    builtin_fixture
    exported_suite_fixture
    exported_global_fixture
    "numeric_literals(1e-3, 42u)"
    "qualified_template(values::template make<int>())"
    "qualified_operator(values::operator+(values::Value{1}, values::Value{2}))"
    exported_async)
  gentest_check_run_or_fail(
    COMMAND "${_exe}" "--run=module_registration/${_case}"
    WORKING_DIRECTORY "${_build_dir}"
    STRIP_TRAILING_WHITESPACE)
endforeach()

gentest_check_run_or_fail(
  COMMAND "${_exe}" "--run=module_registration/short_body(next_value())" --no-color
  WORKING_DIRECTORY "${_build_dir}"
  OUTPUT_VARIABLE _overload_out)
if(NOT _overload_out MATCHES "Summary: passed 1/1")
  message(FATAL_ERROR "Expected the annotated short overload to run.\n${_overload_out}")
endif()

gentest_check_run_or_fail(
  COMMAND "${_exe}" --list-json
  WORKING_DIRECTORY "${_build_dir}"
  OUTPUT_VARIABLE _inventory)
string(JSON _size LENGTH "${_inventory}")
math(EXPR _last "${_size} - 1")
set(_death FALSE)
foreach(_index RANGE 0 ${_last})
  string(JSON _name GET "${_inventory}" ${_index} name)
  if(_name STREQUAL "story034_module_registration/module_registration/commented_death")
    string(JSON _death GET "${_inventory}" ${_index} is_death)
    break()
  endif()
endforeach()
if(NOT _death)
  message(FATAL_ERROR "Expected commented_death in the death-test inventory.\n${_inventory}")
endif()

set(_blocked_junit "${_build_dir}/blocked_shared_fixture.xml")
gentest_prepare_fixture_command(_blocked_command COMMAND
  "${CMAKE_COMMAND}" -E env GENTEST_STORY034_BLOCKED_FIXTURE=1 "${_exe}"
    --run=module_registration/blocked_shared_fixture
    --kind=test
    "--junit=${_blocked_junit}")
execute_process(
  COMMAND ${_blocked_command}
  WORKING_DIRECTORY "${_build_dir}"
  RESULT_VARIABLE _blocked_rc
  OUTPUT_VARIABLE _blocked_out
  ERROR_VARIABLE _blocked_err
  OUTPUT_STRIP_TRAILING_WHITESPACE
  ERROR_STRIP_TRAILING_WHITESPACE)
if(_blocked_rc EQUAL 0)
  message(FATAL_ERROR "Expected module blocked shared fixture case to fail.\n${_blocked_out}\n${_blocked_err}")
endif()
set(_blocked_combined "${_blocked_out}\n${_blocked_err}")
foreach(_required IN ITEMS
    "module_registration/blocked_shared_fixture"
    "shared fixture unavailable for 'story034_module_registration::blocked_scope::NullSuiteFixture': fixture allocation returned null"
    "Summary: passed 0/1; failed 1; skipped 0; blocked 1; xfail 0; xpass 0.")
  string(FIND "${_blocked_combined}" "${_required}" _required_pos)
  if(_required_pos EQUAL -1)
    message(FATAL_ERROR "Expected blocked module run output to contain '${_required}'.\n${_blocked_combined}")
  endif()
endforeach()
if(NOT EXISTS "${_blocked_junit}")
  message(FATAL_ERROR "Expected blocked module JUnit report '${_blocked_junit}'")
endif()
file(READ "${_blocked_junit}" _blocked_junit_text)
foreach(_required IN ITEMS
    "tests=\"1\" failures=\"0\" skipped=\"0\" errors=\"2\""
    "<error type=\"blocked\" message=\"blocked: shared fixture unavailable for 'story034_module_registration::blocked_scope::NullSuiteFixture': fixture allocation returned null\"/>")
  string(FIND "${_blocked_junit_text}" "${_required}" _required_pos)
  if(_required_pos EQUAL -1)
    message(FATAL_ERROR "Expected blocked module JUnit to contain '${_required}'.\n${_blocked_junit_text}")
  endif()
endforeach()

set(_registration_source "${_generated_output_dir}/tu_0000_cases.registration.gentest.cpp")
if(NOT EXISTS "${_registration_source}")
  message(FATAL_ERROR "Expected generated registration source '${_registration_source}'")
endif()
file(READ "${_registration_source}" _registration_text)
foreach(_required IN ITEMS
    "import gentest.story034.module_registration;"
    "#include \"tu_0000_cases.gentest.h\"")
  string(FIND "${_registration_text}" "${_required}" _required_pos)
  if(_required_pos EQUAL -1)
    message(FATAL_ERROR "Generated registration source is missing '${_required}'.\n${_registration_text}")
  endif()
endforeach()
foreach(_forbidden IN ITEMS
    "module gentest.story034.module_registration;"
    "cases.cppm")
  string(FIND "${_registration_text}" "${_forbidden}" _forbidden_pos)
  if(NOT _forbidden_pos EQUAL -1)
    message(FATAL_ERROR "Generated registration source must not contain '${_forbidden}'.\n${_registration_text}")
  endif()
endforeach()

set(_manifest "${_generated_output_dir}/${_target_id}.artifact_manifest.json")
if(NOT EXISTS "${_manifest}")
  message(FATAL_ERROR "Expected generated artifact manifest '${_manifest}'")
endif()
gentest_check_run_or_fail(
  COMMAND "${Python3_EXECUTABLE}" "${GENTEST_SOURCE_DIR}/tests/scripts/check_artifact_manifest_schema.py"
    "${GENTEST_SOURCE_DIR}/docs/schemas/gentest.artifact_manifest.v1.schema.json" "${_manifest}"
  STRIP_TRAILING_WHITESPACE)
file(READ "${_manifest}" _manifest_json)
string(JSON _manifest_schema GET "${_manifest_json}" schema)
string(JSON _source_kind GET "${_manifest_json}" sources 0 kind)
string(JSON _source_module GET "${_manifest_json}" sources 0 module)
string(JSON _source_context GET "${_manifest_json}" sources 0 compile_context_id)
string(JSON _source_registration GET "${_manifest_json}" sources 0 registration_output)
string(JSON _artifact_path GET "${_manifest_json}" artifacts 0 path)
string(JSON _artifact_compile_as GET "${_manifest_json}" artifacts 0 compile_as)
string(JSON _artifact_module GET "${_manifest_json}" artifacts 0 module)
string(JSON _artifact_import GET "${_manifest_json}" artifacts 0 imports 0)
string(JSON _artifact_context GET "${_manifest_json}" artifacts 0 compile_context_id)
string(JSON _artifact_scan GET "${_manifest_json}" artifacts 0 requires_module_scan)
set(_expected_context "${_target_id}:${_src_dir}/cases.cppm")

foreach(_actual_expected IN ITEMS
    "_manifest_schema=gentest.artifact_manifest.v1"
    "_source_kind=module-primary-interface"
    "_source_module=gentest.story034.module_registration"
    "_source_context=${_expected_context}"
    "_source_registration=${_registration_source}"
    "_artifact_path=${_registration_source}"
    "_artifact_compile_as=cxx-module-importer-registration"
    "_artifact_module=gentest.story034.module_registration"
    "_artifact_import=gentest.story034.module_registration"
    "_artifact_context=${_expected_context}"
    "_artifact_scan=ON")
  string(REPLACE "=" ";" _pair "${_actual_expected}")
  list(GET _pair 0 _actual_var)
  list(GET _pair 1 _expected_value)
  if(NOT "${${_actual_var}}" STREQUAL "${_expected_value}")
    message(FATAL_ERROR "Manifest mismatch for ${_actual_var}: expected '${_expected_value}', got '${${_actual_var}}'.\n${_manifest_json}")
  endif()
endforeach()

set(_validation_stamp "${_generated_output_dir}/${_target_id}.artifact_manifest.validated")
if(NOT EXISTS "${_validation_stamp}")
  message(FATAL_ERROR "Expected manifest validation stamp '${_validation_stamp}'")
endif()

set(_compdb "${_build_dir}/compile_commands.json")
if(NOT EXISTS "${_compdb}")
  message(FATAL_ERROR "Expected compile_commands.json at '${_compdb}'")
endif()
file(READ "${_compdb}" _compdb_json)
string(REPLACE "\\\\" "/" _compdb_json_normalized "${_compdb_json}")
string(REPLACE "\\" "/" _compdb_json_normalized "${_compdb_json_normalized}")
foreach(_expected_entry IN ITEMS
    "${_src_dir}/cases.cppm"
    "${_registration_source}")
  set(_expected_entry_normalized "${_expected_entry}")
  string(REPLACE "\\\\" "/" _expected_entry_normalized "${_expected_entry_normalized}")
  string(REPLACE "\\" "/" _expected_entry_normalized "${_expected_entry_normalized}")
  string(FIND "${_compdb_json_normalized}" "${_expected_entry_normalized}" _entry_pos)
  if(_entry_pos EQUAL -1)
    message(FATAL_ERROR "Expected compile_commands.json to retain '${_expected_entry}' after path normalization.\n${_compdb_json}")
  endif()
endforeach()

if(GENERATOR STREQUAL "Ninja Multi-Config")
  # CMake's multi-config phony target first refreshes a manually modified
  # custom-command output before it reaches the validation byproduct. The
  # configured artifact contract above is the regression this configuration
  # covers; mutation validation remains covered by the single-config lane.
  message(STATUS "Module registration manifest multi-config regression passed")
  return()
endif()

function(_gentest_expect_manifest_validation_failure expected_substring)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${_build_dir}" ${_build_config_args} --target gentest_codegen_${_target_id}
    WORKING_DIRECTORY "${_work_dir}"
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)
  if(_rc EQUAL 0)
    message(FATAL_ERROR "Expected manifest validation rebuild to fail after corrupting the manifest")
  endif()
  set(_combined "${_out}\n${_err}")
  string(FIND "${_combined}" "${expected_substring}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected manifest validation failure to contain '${expected_substring}'.\n--- stdout ---\n${_out}\n--- stderr ---\n${_err}")
  endif()
endfunction()

string(JSON _bad_manifest_json REMOVE "${_manifest_json}" artifacts 0 imports)
file(WRITE "${_manifest}" "${_bad_manifest_json}\n")
file(REMOVE "${_validation_stamp}")
_gentest_expect_manifest_validation_failure("artifacts[0] field 'imports' must be an array")

string(JSON _bad_manifest_json SET "${_manifest_json}" artifacts 0 imports 0 "\"gentest.story034.wrong_import\"")
file(WRITE "${_manifest}" "${_bad_manifest_json}\n")
file(REMOVE "${_validation_stamp}")
_gentest_expect_manifest_validation_failure("artifacts[0].imports[0] mismatch")

string(JSON _bad_manifest_json SET "${_manifest_json}" artifacts 0 imports 1 "\"gentest.story034.extra_import\"")
file(WRITE "${_manifest}" "${_bad_manifest_json}\n")
file(REMOVE "${_validation_stamp}")
_gentest_expect_manifest_validation_failure("artifacts[0].imports has 2 entries, expected 1")

set(_bad_registration_source "${_generated_output_dir}/not_declared.registration.gentest.cpp")
string(JSON _bad_manifest_json SET "${_manifest_json}" artifacts 0 path "\"${_bad_registration_source}\"")
file(WRITE "${_manifest}" "${_bad_manifest_json}\n")
file(REMOVE "${_validation_stamp}")
_gentest_expect_manifest_validation_failure("artifacts[0].path mismatch")

string(JSON _bad_manifest_json SET "${_manifest_json}" sources 0 module "\"gentest.story034.wrong_module\"")
string(JSON _bad_manifest_json SET "${_bad_manifest_json}" artifacts 0 module "\"gentest.story034.wrong_module\"")
file(WRITE "${_manifest}" "${_bad_manifest_json}\n")
file(REMOVE "${_validation_stamp}")
_gentest_expect_manifest_validation_failure("sources[0].module mismatch")

function(_gentest_expect_codegen_failure scenario expected_substring)
  set(_scenario_build_dir "${_work_dir}/build_${scenario}")
  gentest_check_run_or_fail(
    COMMAND
      "${CMAKE_COMMAND}"
      ${_cmake_gen_args}
      -S "${_src_dir}"
      -B "${_scenario_build_dir}"
      ${_cmake_cache_args}
      "-DGENTEST_VISIBILITY_SCENARIO=${scenario}"
    WORKING_DIRECTORY "${_work_dir}"
    STRIP_TRAILING_WHITESPACE)
  execute_process(
    COMMAND "${CMAKE_COMMAND}" --build "${_scenario_build_dir}" --target module_registration_manifest_tests
    WORKING_DIRECTORY "${_work_dir}"
    RESULT_VARIABLE _scenario_rc
    OUTPUT_VARIABLE _scenario_out
    ERROR_VARIABLE _scenario_err
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_STRIP_TRAILING_WHITESPACE)
  if(_scenario_rc EQUAL 0)
    message(FATAL_ERROR "Expected MODULE_REGISTRATION scenario '${scenario}' to fail")
  endif()
  set(_scenario_combined "${_scenario_out}\n${_scenario_err}")
  foreach(_expected IN LISTS expected_substring ARGN)
    string(FIND "${_scenario_combined}" "${_expected}" _expected_pos)
    if(_expected_pos EQUAL -1)
      message(FATAL_ERROR
        "Codegen scenario '${scenario}' missed '${_expected}'.\n${_scenario_combined}")
    endif()
  endforeach()
endfunction()

_gentest_expect_codegen_failure(
  hidden_case
  "Gentest case is not reachable after importing named module 'gentest.story034.hidden_case'")
_gentest_expect_codegen_failure(
  hidden_fixture
  "fixture type 'story034_hidden_fixture_detail::Fixture' is not reachable after importing named module 'gentest.story034.hidden_fixture'")
_gentest_expect_codegen_failure(
  hidden_template_binding
  "template binding 'detail::Hidden' names 'story034_hidden_template_binding::detail::Hidden' which is not reachable after importing named module 'gentest.story034.hidden_template_binding'")
_gentest_expect_codegen_failure(
  global_fragment_fixture
  "fixture type 'GlobalFragmentFixture' is not reachable after importing named module 'gentest.story034.global_fragment_fixture'")
_gentest_expect_codegen_failure(
  hidden_parameter
  "parameter expression 'detail::hidden_value' names 'story034_hidden_parameter::detail::hidden_value' which is not reachable after importing named module 'gentest.story034.hidden_parameter'"
  "parameter expression 'detail::template make<int>()' names 'story034_hidden_parameter::detail::make' which is not reachable after importing named module 'gentest.story034.hidden_parameter'")
_gentest_expect_codegen_failure(
  hidden_parameter_pack
  "parameter expression 'detail::first' names 'story034_hidden_parameter_pack::detail::first' which is not reachable after importing named module 'gentest.story034.hidden_parameter_pack'")

_gentest_expect_codegen_failure(
  omitted_default
  "cannot bind parameter 'last' after omitted default argument 'first'")

message(STATUS "Module registration manifest regression passed")
