# Lint-only checks for generator
gentest_add_check_exit_code(
    NAME gentest_codegen_check_valid
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/unit/cases.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_namespaced_attrs
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_axis_generators
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_axis_generators.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_parameters_pack
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_parameters_pack.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_fixture_resolution
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_fixture_resolution.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_template_fixture_resolution
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_template_fixture_resolution.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_template_parser_edges
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_template_parser_edges.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_type_quoting_edges
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/codegen_type_quoting.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_cmake_script_test(
    NAME gentest_codegen_warns_unknown_preprocessor_condition
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_unknown_condition_warn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan at ${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_unknown_condition_warn.cppm:6"
        "EXPECT_COUNT_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME gentest_codegen_active_elif_unknown_warn
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_active_elif_unknown_warn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "REQUIRED_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan at ${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_active_elif_unknown_warn.cppm:7"
        "EXPECT_COUNT_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan"
        "EXPECT_COUNT=1")

gentest_add_cmake_script_test(
    NAME gentest_codegen_supported_preprocessor_condition_no_warning
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_supported_condition_nowarn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "FORBID_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan")

gentest_add_cmake_script_test(
    NAME gentest_codegen_dead_elif_unknown_no_warning
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPreprocessorCondition.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/smoke/scan_dead_elif_unknown_nowarn.cppm"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "EXPECT_RC=0"
        "FORBID_SUBSTRING=warning: unable to evaluate preprocessor condition during module/import scan")

gentest_add_cmake_script_test(
    NAME gentest_codegen_compile_command_condition_warnings
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCompileCommandConditionWarnings.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_CURRENT_BINARY_DIR}/tests/gentest_codegen_compile_command_condition_warnings"
        "GENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}")

gentest_add_cmake_script_test(
    NAME gentest_find_supported_ninja_portability
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFindSupportedNinjaPortability.cmake")

gentest_add_check_death(
    NAME gentest_codegen_mis_scoped_attr_keyword
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "attribute 'death' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/mis_scoped_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mis_scoped_attr_value_keyword
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "attribute 'req(\"REQ-MIS-SCOPED\")' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/mis_scoped_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mis_scoped_attr_unqualified_test
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "attribute 'test(\"smoke/mis_scoped/plain\")' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/mis_scoped_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_mixed_std_first
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_std_first
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_std_first/namespaced_attrs_mixed_std_first.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_std_first/namespaced_attrs_mixed_std_first.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/std_first")

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_mixed_scoped_first
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_scoped_first
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_scoped_first/namespaced_attrs_mixed_scoped_first.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_mixed_scoped_first/namespaced_attrs_mixed_scoped_first.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/scoped_first")

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_gentest_first_foreign_after
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_foreign_after
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_foreign_after/namespaced_attrs_gentest_first_foreign_after.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_foreign_after/namespaced_attrs_gentest_first_foreign_after.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/gentest_first_foreign_after")

gentest_add_cmake_script_test(
    NAME gentest_codegen_emit_namespaced_attrs_gentest_first_unscoped_foreign
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFileContains.cmake"
    ARGS
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_unscoped_foreign
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_unscoped_foreign/namespaced_attrs_gentest_first_unscoped_foreign.gentest.h
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespaced_attrs.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "FILE=${CMAKE_CURRENT_BINARY_DIR}/namespaced_attrs_gentest_first_unscoped_foreign/namespaced_attrs_gentest_first_unscoped_foreign.gentest.h"
        "REQUIRED_SUBSTRING=smoke/namespaced/mixed/gentest_first_unscoped_foreign")

# Codegen rejects the namespace attribute suite("..."), removed in gentest 2.0.0.
# The checks match the two halves of its error message, which contains a ';'.
set(_gentest_suite_removed_head "namespace attribute 'suite' was removed in gentest 2.0.0")
set(_gentest_suite_removed_tail "Name cases with test(\"...\") or split them into separate test executables instead")

gentest_add_cmake_script_test(
    NAME gentest_codegen_namespace_suite_attr_with_trailing_comment
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespace_suite_comment.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=${_gentest_suite_removed_head}|${_gentest_suite_removed_tail} (namespace smoke::suite_comment_backscan)")

gentest_add_cmake_script_test(
    NAME gentest_codegen_namespace_suite_diag_dedup
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespace_suite_diag_dedup.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "EXPECT_RC=1"
        "REQUIRED_SUBSTRINGS=${_gentest_suite_removed_tail} (namespace duplicate_scope)|${_gentest_suite_removed_tail} (namespace removed_scope)"
        "EXPECT_COUNT_SUBSTRING=${_gentest_suite_removed_head}"
        "EXPECT_COUNT=2"
        "FORBID_SUBSTRINGS=(namespace foreign_scope)|duplicate gentest namespace attribute")

gentest_add_cmake_script_test(
    NAME gentest_codegen_namespace_suite_mis_scoped_dedup
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckNoSubstring.cmake"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/namespace_suite_diag_dedup.cpp
        --
        ${_gentest_codegen_direct_clang_args}
    DEFINES
        "EXPECT_RC=1"
        "EXPECT_COUNT_SUBSTRING=attribute 'suite(\"smoke/namespace_diag/plain\")' must use '[[using gentest: ...]]' or explicit 'gentest::' qualification"
        "EXPECT_COUNT=1")
unset(_gentest_suite_removed_head)
unset(_gentest_suite_removed_tail)

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_unknown_attr
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown gentest attribute 'unknown' (will_fail)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_benchmark_options
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'bench_time(\"supplied\")' requires 'bench_once'"
    ARGS
        --check
        --require-benchmark-api-version=1
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_benchmark_options.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_reject_unsupported_benchmark_api
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unsupported required benchmark API version 2; this generator supports version 1"
    ARGS --check --require-benchmark-api-version=2)

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_duplicate_template_attr
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "duplicate 'template' attribute for the same parameter (duplicate_template_attr)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_template_pack_bare
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "template parameter pack 'Cs' requires parenthesized rows in 'template(Cs, ...)' (template_pack_bare)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_check_invalid_template_nonpack_row
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "non-pack template parameter 'C' does not accept parenthesized rows in 'template(C, ...)' (template_nonpack_row)"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_attrs.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_template_parenthesized_nttp_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/template_parenthesized_nttp_ok.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_check_invalid_template_pack_empty_cells
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 1
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_template_pack_empty_cells.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_baseline_requires_bench
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'baseline' requires 'bench' or 'jitter'"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/baseline_requires_bench.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_unknown_parameters_name
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown parameter name 'missing' in parameters(...)"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_unknown_row_name
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown parameter name 'absent' in parameter_rows(...)"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_unknown_pack_name
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "unknown parameter name 'missing' in parameters_pack(...)"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_duplicate_axis
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameter 'i' has more than one list of values"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_overlap_pack
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameter 'i' is listed more than once"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_range_inconsistent
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_range for 'i' has inconsistent bounds"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_range_invalid_suffix
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "start '0uu' is not an integer literal"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_discovery.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_range_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_range not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_range_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_linspace_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_linspace not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_linspace_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_geom_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "parameters_geom not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_geom_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_invalid_axis_logspace_unsupported
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "logspace not supported for parameter type"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/invalid_axis_logspace_unsupported.cpp
        --
        ${_gentest_codegen_direct_clang_args})

# Generator negative tests for mocks: robust diagnostics
set(_gentest_codegen_discover_mocks_arg --discover-mocks)

gentest_add_check_death(
    NAME gentest_codegen_mock_incomplete_virtual_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "gentest::mock<T>: target type is incomplete"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/incomplete_virtual_ref.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_virtual_defined_in_cpp_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/virtual_defined_in_cpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_cpp_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_cpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_header_main_tu_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/header_main_tu.hpp
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_cu_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_cu.cu
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_cpp_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_cpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_cppm_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "target definition must be in a header or header module"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_cppm.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_cu_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 1
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_cu.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_noext_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_noext.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_nonvirtual_defined_in_included_mpp_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/nonvirtual_defined_in_included_mpp.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_exit_code(
    NAME gentest_codegen_mock_emit_header_main_tu_ok
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    EXPECT_RC 0
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu/mock_emit_header_main_tu.gentest.h
        --mock-registry
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_registry.hpp
        --mock-impl
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_impl.hpp
        --mock-domain-registry-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_registry__domain_0000_header.hpp
        --mock-domain-impl-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_emit_header_main_tu_mock_impl__domain_0000_header.hpp
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/header_main_tu.hpp
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})

if(WIN32)
    gentest_add_cmake_script_test(
        NAME gentest_codegen_mock_cross_root_include_windows
        NO_EMULATOR
        PROG ${_gentest_codegen_prog}
        SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMockCrossRootInclude.cmake"
        DEFINES
            "BUILD_ROOT=${CMAKE_BINARY_DIR}"
            "PROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
            "TESTS_SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
            "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
            "CROSS_TARGET_ARG=${_gentest_codegen_cross_target_arg}")
endif()

gentest_add_cmake_script_test(
    NAME gentest_codegen_mock_symlink_include
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMockSymlinkInclude.cmake"
    DEFINES
        "BUILD_ROOT=${CMAKE_BINARY_DIR}"
        "PROJECT_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "CODEGEN_STD=${_gentest_codegen_scan_std_flag}"
        "CROSS_TARGET_ARG=${_gentest_codegen_cross_target_arg}")

gentest_add_check_death(
    NAME gentest_codegen_mock_anonymous_namespace_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "cannot mock a type in an anonymous namespace"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/anonymous_namespace_type.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_mock_local_class_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "cannot mock a local class"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/local_class.cpp
        --
        ${_gentest_codegen_direct_clang_args})
# The native mock class is named `mock`; a mocked method of that name cannot be generated.
gentest_add_check_death(
    NAME gentest_codegen_mock_method_named_mock_msg
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "cannot mock a method named 'mock' (mockname::Framework::mock)"
    ARGS
        ${_gentest_codegen_discover_mocks_arg}
        --tu-out-dir
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock
        --tu-header-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock/mock_method_named_mock.gentest.h
        --mock-registry
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_registry.hpp
        --mock-impl
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_impl.hpp
        --mock-domain-registry-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_registry__domain_0000_header.hpp
        --mock-domain-impl-output
        ${CMAKE_CURRENT_BINARY_DIR}/mock_method_named_mock_mock_impl__domain_0000_header.hpp
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/method_named_mock.hpp
        --
        ${_gentest_codegen_direct_cxx_language_clang_args})
set_property(TEST gentest_codegen_mock_method_named_mock_msg APPEND PROPERTY LABELS "codegen")

# Dropping one member template can let a forbidden call reach its real implementation.
foreach(_shape IN ITEMS constrained deduced)
    if(_shape STREQUAL "constrained")
        set(_define -DTEST_CONSTRAINED)
        set(_reason "constrained or abbreviated member templates")
    else()
        set(_define "")
        set(_reason "deduced or decltype member template returns")
    endif()
    gentest_add_check_death(
        NAME gentest_codegen_mock_${_shape}_template
        NO_EMULATOR
        PROG ${_gentest_codegen_prog}
        REQUIRED_SUBSTRING "gentest::mock does not support ${_reason}: Api::omitted"
        ARGS
            ${_gentest_codegen_discover_mocks_arg}
            --check
            --compdb
            ${CMAKE_BINARY_DIR}
            ${CMAKE_CURRENT_SOURCE_DIR}/mock_errors/unsupported_template.hpp
            --
            ${_gentest_codegen_direct_cxx_language_clang_args}
            ${_define})
    set_property(TEST gentest_codegen_mock_${_shape}_template APPEND PROPERTY LABELS "codegen")
endforeach()
unset(_gentest_codegen_discover_mocks_arg)

# Generator negative tests for fixtures: disallow member tests on suite/global under strict mode
gentest_add_check_death(
    NAME gentest_codegen_fixture_suite_member_illegal
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "suite fixtures cannot declare member tests"
    ENV_VARS GENTEST_STRICT_FIXTURE=1
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/suite_member_test.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_fixture_global_member_illegal
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "global fixtures cannot declare member tests"
    ENV_VARS GENTEST_STRICT_FIXTURE=1
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/global_member_test.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_fixture_namespace_scope
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "fixture 'outer_a::inner::SharedFx' is not in an ancestor namespace"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/namespace_scope.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_async_template_bench
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "gentest::awaitable<T> return types are supported only for test cases"
    ARGS
        --check
        --compdb ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/smoke/async_template_bench.cpp
        -- ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_async_multiple_shared_fixtures
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "async tests may depend on at most one suite/global fixture parameter"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/async_multiple_shared_fixtures.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_top_level_suite_fixture
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'fixture(suite)' requires an enclosing named namespace to derive a suite path"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/top_level_suite_fixture.cpp
        --
        ${_gentest_codegen_direct_clang_args})

gentest_add_check_death(
    NAME gentest_codegen_fixture_attr_removed
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    REQUIRED_SUBSTRING "'fixtures(...)' was removed; infer fixtures from function parameters instead"
    ARGS
        --check
        --compdb
        ${CMAKE_BINARY_DIR}
        ${CMAKE_CURRENT_SOURCE_DIR}/fixture_errors/fixtures_attribute_removed.cpp
        --
        ${_gentest_codegen_direct_clang_args})

# Label codegen/clang-tooling checks so valgrind workflows can exclude them by default.
set_tests_properties(
    gentest_codegen_check_valid
    gentest_codegen_check_namespaced_attrs
    gentest_codegen_check_axis_generators
    gentest_codegen_check_parameters_pack
    gentest_codegen_check_template_fixture_resolution
    gentest_codegen_mis_scoped_attr_keyword
    gentest_codegen_mis_scoped_attr_value_keyword
    gentest_codegen_mis_scoped_attr_unqualified_test
    gentest_codegen_namespace_suite_attr_with_trailing_comment
    gentest_codegen_namespace_suite_diag_dedup
    gentest_codegen_namespace_suite_mis_scoped_dedup
    gentest_codegen_check_invalid_unknown_attr
    gentest_codegen_check_invalid_duplicate_template_attr
    gentest_codegen_check_invalid_template_pack_bare
    gentest_codegen_check_invalid_template_nonpack_row
    gentest_codegen_check_template_parenthesized_nttp_ok
    gentest_codegen_check_invalid_template_pack_empty_cells
    gentest_codegen_baseline_requires_bench
    gentest_codegen_invalid_axis_unknown_parameters_name
    gentest_codegen_invalid_axis_unknown_pack_name
    gentest_codegen_invalid_axis_unknown_row_name
    gentest_codegen_invalid_axis_duplicate_axis
    gentest_codegen_invalid_axis_overlap_pack
    gentest_codegen_invalid_axis_range_inconsistent
    gentest_codegen_invalid_axis_range_invalid_suffix
    gentest_codegen_invalid_axis_range_unsupported
    gentest_codegen_invalid_axis_linspace_unsupported
    gentest_codegen_invalid_axis_geom_unsupported
    gentest_codegen_invalid_axis_logspace_unsupported
    gentest_codegen_mock_incomplete_virtual_msg
    gentest_codegen_mock_virtual_defined_in_cpp_msg
    gentest_codegen_mock_nonvirtual_defined_in_cpp_msg
    gentest_codegen_mock_header_main_tu_ok
    gentest_codegen_mock_nonvirtual_defined_in_cu_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_cpp_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_cppm_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_cu_msg
    gentest_codegen_mock_nonvirtual_defined_in_included_noext_ok
    gentest_codegen_mock_nonvirtual_defined_in_included_mpp_ok
    gentest_codegen_mock_emit_header_main_tu_ok
    gentest_codegen_mock_anonymous_namespace_msg
    gentest_codegen_mock_local_class_msg
    gentest_codegen_fixture_suite_member_illegal
    gentest_codegen_fixture_global_member_illegal
    gentest_codegen_fixture_namespace_scope
    gentest_codegen_top_level_suite_fixture
    gentest_codegen_fixture_attr_removed
    PROPERTIES LABELS "codegen")

if(WIN32)
    set_property(TEST gentest_codegen_mock_cross_root_include_windows APPEND PROPERTY LABELS "codegen")
endif()
set_property(TEST gentest_codegen_mock_symlink_include APPEND PROPERTY LABELS "codegen")
