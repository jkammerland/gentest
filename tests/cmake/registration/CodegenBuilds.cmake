_gentest_add_cmake_helper_test(
    gentest_codegen_tu_depfile_aggregation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTuDepfileAggregation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_tu_depfile_aggregation APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_depfile_write_failure
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTuDepfileAggregation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DMODE=write_failure)
set_property(TEST gentest_codegen_depfile_write_failure APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_tu_depfile_escaped_paths
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTuDepfileAggregation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DMODE=escaped_paths)
set_property(TEST gentest_codegen_tu_depfile_escaped_paths APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_cli_validation_warnings
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCliValidationWarnings.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_cli_validation_warnings APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_legacy_manifest_mode_removed
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckLegacyManifestModeRemoved.cmake
    cmake
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_legacy_manifest_mode_removed APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_mock_manifest_split
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMockManifestSplit.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_mock_manifest_split APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_mock_registration_manifest
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockRegistrationManifest.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_module_mock_registration_manifest APPEND PROPERTY LABELS "codegen;modules")

gentest_add_fixture_prefix_test(
    DEFAULT
    gentest_codegen_artifact_protocol_direct_invocation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckArtifactProtocolDirectInvocation.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_artifact_protocol_direct_invocation APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_response_file_expansion
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenResponseFileExpansion.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_response_file_expansion APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_synthetic_compdb_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSyntheticFallback.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_synthetic_compdb_fallback APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_axis_generators
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_axis_generators.cpp
    -DEXPECT_CASE_COUNT=45
    "-DREQUIRED_SUBSTRINGS=return ::range_many(1);;return ::range_descending_int(5);;return ::range_descending_int(3);;return ::range_descending_int(1);;return ::range_step_zero_int(1);;return ::range_step_zero_int(2);;return ::range_step_zero_int(3);;return ::range_float_many(0);;return ::range_float_many(0.25);;return ::range_float_many(0.5);;return ::range_float_descending(1);;return ::range_float_descending(0.75);;return ::range_float_descending(0.5);;return ::linspace_many(0.25);;return ::linspace_many_int(1);;return ::linspace_many_int(3);;return ::linspace_many_int(5);;return ::geom_many(8);;return ::geom_many_float(1.5);;return ::geom_many_float(3);;return ::geom_many_float(6);;return ::logspace_many(1000);;return ::logspace_many_int(1);;return ::logspace_many_int(2);;return ::logspace_many_int(4);;return ::logspace_many_int(8);;.name = \"smoke/axis_generators/logspace_many(0.10000000000000001)\"")
set_property(TEST gentest_codegen_emit_axis_generators APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_narrow_sync_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_simple.cpp
    -DEXPECT_CASE_COUNT=2
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/registration_runtime.h\";;.name = \"narrow/simple/mixed_metadata\";;.owner = \"headers\""
    "-DREJECTED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\"")
set_property(TEST gentest_codegen_emit_narrow_sync_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_narrow_local_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_local.cpp
    -DEXPECT_CASE_COUNT=4
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/fixture_storage.h\";;gentest_run_with_local_teardown(;;return typed<long>();"
    "-DREJECTED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\";;gentest_async_local_teardown_guard;;_bench_state();;fmt::")
set_property(TEST gentest_codegen_emit_narrow_local_preamble APPEND PROPERTY LABELS "codegen;headers")

# A synchronous case would skip the async hooks of its local fixture.
_gentest_add_cmake_helper_test(
    gentest_codegen_rejects_sync_case_async_hooks
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    "-DEXPECT_COMPILE_ERROR=a synchronous case can't run the async hooks of a local fixture"
    -DSMOKE_SOURCE=tests/smoke/codegen_sync_case_async_hooks.cpp
    -DEXPECT_CASE_COUNT=1)
set_property(TEST gentest_codegen_rejects_sync_case_async_hooks APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_async_full_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_async.cpp
    -DEXPECT_CASE_COUNT=1
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\";;.is_async = true")
set_property(TEST gentest_codegen_emit_async_full_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_measured_full_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_measured.cpp
    -DEXPECT_CASE_COUNT=2
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\";;.is_benchmark = true;;.is_jitter = true")
set_property(TEST gentest_codegen_emit_measured_full_preamble APPEND PROPERTY LABELS "codegen;headers")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_mock_full_preamble
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DDISCOVER_MOCKS=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_narrow_preamble_mock.cpp
    -DEXPECT_CASE_COUNT=1
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/async.h\";;#include \"gentest/detail/generated_runtime.h\"")
set_property(TEST gentest_codegen_emit_mock_full_preamble APPEND PROPERTY LABELS "codegen;headers;mocks")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_parameters_pack
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_parameters_pack.cpp
    -DEXPECT_CASE_COUNT=6
    "-DREJECTED_SUBSTRINGS=#include \"gentest/detail/generated_runtime.h\";;bench_phase()"
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/registration_runtime.h\";;return pack_rows(1, 2);;return pack_rows(3, 4);;return pack_mixed(10, 20, 7);;return pack_mixed(30, 40, 8);;.name = \"smoke/parameters_pack/mixed(10, 20, 7)\"")
set_property(TEST gentest_codegen_emit_parameters_pack APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_fixture_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_fixture_resolution.cpp
    -DEXPECT_CASE_COUNT=2
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/generated_runtime.h\";;gentest_init_fixture(fx0_, \"smoke::fixture_resolution::LocalFixture\");;gentest_init_shared_fixture(fx0_, ::gentest::detail::SharedFixtureScope::Suite, \"smoke/fixture_resolution\", \"smoke::fixture_resolution::SharedSuiteFixture\")"
    "-DREJECTED_SUBSTRINGS=#include \"gentest/detail/fixture_runtime.h\";;#include \"gentest/detail/registry_runtime.h\"")
set_property(TEST gentest_codegen_emit_fixture_resolution APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_template_fixture_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DCXX_COMPILER=${CMAKE_CXX_COMPILER}
    -DEXPECT_COMPILE=ON
    -DSMOKE_SOURCE=tests/smoke/codegen_template_fixture_resolution.cpp
    -DEXPECT_CASE_COUNT=2)
set_property(TEST gentest_codegen_emit_template_fixture_resolution APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_template_parser_edges
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_template_parser_edges.cpp
    -DEXPECT_CASE_COUNT=7
    "-DREJECTED_SUBSTRINGS=#include \"gentest/detail/generated_runtime.h\";;bench_phase()"
    "-DREQUIRED_SUBSTRINGS=#include \"gentest/detail/registration_runtime.h\";;return template_parser_template_template<std::list, std::pair<int, std::array<long, 2>>>();;return template_parser_template_template<std::vector, std::pair<int, std::array<long, 2>>>();;return template_parser_type_char<std::pair<int, std::array<long, 2>>, '\\''>();;return template_parser_type_char<std::pair<int, std::array<long, 2>>, '\\n'>();;return template_parser_syntax_sensitive<decltype(\"a,b\"), decltype(\"\\\"edge\\\"\"), std::integral_constant<int, 1> const>();;return template_parser_char_prefixes<u8'c', u'd', U'e', L'f'>();;.name = \"smoke/template_parser_edges/type_char<std::pair<int, std::array<long, 2>>,'\\\\''>\"")
set_property(TEST gentest_codegen_emit_template_parser_edges APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_emit_type_quoting
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSmokeEmission.cmake
    cmake
    -DPROG=${_gentest_codegen_prog}
    -DCOMPDB_ROOT=${CMAKE_BINARY_DIR}
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg}
    -DSMOKE_SOURCE=tests/smoke/codegen_type_quoting.cpp
    -DEXPECT_CASE_COUNT=21
    "-DREQUIRED_SUBSTRINGS=return ::char_params('\\'');;return ::char_params('\\\\');;return ::char16_params(u'D');;return ::char32_params(U'F');;return ::char8_params(u8'C');;return ::utf16_cstr(u\"hello\");;return ::utf32_cstr(U\"Dog\");;return ::utf8_string_view(u8\"beta\");;return ::wchar_params(L'Q');;return ::wide_string_view(L\"Wide\")")
set_property(TEST gentest_codegen_emit_type_quoting APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_env_wrapped_compiler
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenEnvWrappedCompiler.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_env_wrapped_compiler APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_linux_thread_stack_size
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenLinuxThreadStackSize.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_linux_thread_stack_size APPEND PROPERTY LABELS "codegen")

_gentest_project_check(codegen_module_command_retargeting CheckCodegenModuleCommandRetargeting cmake)
set_property(TEST gentest_codegen_module_command_retargeting APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_scoped_traversal
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenScopedTraversal.cmake
    cmake
    -DCODEGEN_STD=${_gentest_codegen_scan_std_flag}
    -DTARGET_ARG=${_gentest_codegen_cross_target_arg})
set_property(TEST gentest_codegen_scoped_traversal APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_forced_nonclang_compiler_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenForcedNonclangCompilerFallback.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_forced_nonclang_compiler_fallback APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_explicit_host_clang
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenExplicitHostClang.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_explicit_host_clang APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_cache_resource_dir_isolation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenModuleCacheResourceDirIsolation.cmake
    cmake
    -DPROG=${_gentest_codegen_prog})
set_property(TEST gentest_codegen_module_cache_resource_dir_isolation APPEND PROPERTY LABELS "codegen")

_gentest_project_check(public_mock_module_gcc CheckPublicMockModuleGccFailure cmake)
set_property(TEST gentest_public_mock_module_gcc APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_mixed_module_mock_registry
    ${PROJECT_SOURCE_DIR}/tests/cmake/mixed_module_mock_registry
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckMixedModuleMockRegistry.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_mixed_module_mock_registry APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_additive_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_additive_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockAdditiveVisibility.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_additive_visibility APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockImportedSibling.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_imported_sibling APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_file_names
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_file_names
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleFileNames.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_file_names APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_file_names_multi_config
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_file_names
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleFileNames.cmake
    "cmake;modules;multiconfig"
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    "-DGENERATOR=Ninja Multi-Config")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_multi_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_multi_imported_sibling
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockMultiImportedSibling.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_multi_imported_sibling APPEND PROPERTY LABELS "modules")
