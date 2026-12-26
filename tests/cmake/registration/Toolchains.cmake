# Direct-invocation regressions for attribute discovery, axis expansion and
# registration rendering; one scenario per defect.
foreach(_gentest_cdr_scenario IN ITEMS
        omitted_default_argument
        quiet_clang_parse_error
        active_header_imports
        shell_operator_arguments
        attribute_text_scan
        attribute_macros
        listed_system_header
        global_fixture_type
        numeric_axes
        string_literal_parameters
        template_fixture_bindings
        unnameable_fixture_types
        display_name_uniqueness
        member_template_arguments
        argument_splitting
        discarded_results
        death_parameter_transfer
        additive_include_boundary
        placeholder_like_text
        fallback_header_extensions
        gcc_only_options
        precompiled_header_options)
    _gentest_add_cmake_helper_test(
        gentest_codegen_discovery_regression_${_gentest_cdr_scenario}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenDiscoveryRegressions.cmake
        cmake
        -DSCENARIO=${_gentest_cdr_scenario})
    set_property(TEST gentest_codegen_discovery_regression_${_gentest_cdr_scenario} APPEND PROPERTY LABELS "codegen")
endforeach()
unset(_gentest_cdr_scenario)

gentest_add_fixture_prefix_test(
    CLANG
    gentest_codegen_header_shared_fixture_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/manifest_header_shared_fixture_visibility
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckManifestHeaderSharedFixtureVisibility.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_header_shared_fixture_visibility APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_external_include_module_resolution
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenExternalIncludeModuleResolution.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_external_include_module_resolution APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_msvc_modmap_external_module
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenMsvcModmapExternalModule.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_msvc_modmap_external_module APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_module_provider_driver
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleProviderDriver.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_module_provider_driver APPEND PROPERTY LABELS "codegen")

if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    _gentest_add_cmake_helper_test(
        gentest_codegen_module_reuse
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleReuse.cmake
        modules
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
    set_property(TEST gentest_codegen_module_reuse APPEND PROPERTY LABELS "codegen")

    _gentest_add_cmake_helper_test(
        gentest_codegen_module_discovery
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleDiscovery.cmake
        modules
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
    set_property(TEST gentest_codegen_module_discovery APPEND PROPERTY LABELS "codegen")
endif()

# CMake 4.4 supports the clang-cl module scanner for this Windows cross fixture.
if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.4)
    _gentest_add_cmake_helper_test(
        gentest_codegen_installed_cl_provider_output
        ${PROJECT_SOURCE_DIR}/tests/cmake/module_provider_scan
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstalledClProviderOutput.cmake
        modules
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
    set_property(TEST gentest_codegen_installed_cl_provider_output APPEND PROPERTY LABELS "codegen")
endif()

_gentest_add_cmake_helper_test(
    gentest_codegen_separate_module_flag_strip
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenSeparateModuleFlagStrip.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_separate_module_flag_strip APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_scan_deps_joined_module_file
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenScanDepsJoinedModuleFile.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_scan_deps_joined_module_file APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_public_module_detail_hidden
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleDetailHidden.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_public_module_detail_hidden APPEND PROPERTY LABELS "modules")

_gentest_project_check(outcome_matrix_stale_junit_guard CheckOutcomeConsistencyMatrixStaleJunit cmake)

_gentest_project_check(windows_debug_death_skip_gate CheckWindowsDebugDeathSkipGate cmake)
set_property(TEST gentest_windows_debug_death_skip_gate APPEND PROPERTY LABELS "concurrency;platform")

_gentest_add_cmake_helper_test(
    gentest_runtime_shared_context_exports
    ${PROJECT_SOURCE_DIR}/tests/cmake/runtime_shared_context_exports
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRuntimeSharedContextExports.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_runtime_shared_context_exports APPEND PROPERTY LABELS "runtime")

_gentest_add_cmake_helper_test(
    gentest_install_only_codegen_default
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstallOnlyCodegenDefault.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

_gentest_add_cmake_helper_test(
    gentest_codegen_consumer_compile_commands
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenConsumerCompileCommands.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_consumer_compile_commands APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_subproject_consumer_defaults
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSubprojectConsumerDefaults.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

# Exercise ordinary package fallback, including a parent-owned version rejection.
foreach(_gentest_selection_case IN ITEMS
        source_only installed_only installed_then_source mixed_required mixed_quiet
        parent_required parent_quiet parent_reject_required parent_reject_quiet
        parent_reject_basic_required parent_reject_basic_quiet
        parent_component_required parent_component_quiet)
    _gentest_add_cmake_helper_test(
        gentest_source_package_selection_${_gentest_selection_case}
        ${PROJECT_SOURCE_DIR}/tests/cmake/source_package_selection
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSourcePackageSelection.cmake
        cmake
        -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
        -DCASE=${_gentest_selection_case})
    set_property(TEST gentest_source_package_selection_${_gentest_selection_case} APPEND PROPERTY LABELS "package")
endforeach()
unset(_gentest_selection_case)

_gentest_add_cmake_helper_test(
    gentest_plain_additive_no_module_scan
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPlainTuWrapperNoModuleScan.cmake
    codegen
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

_gentest_add_cmake_helper_test(
    gentest_fmt_version_metadata_guard
    ${PROJECT_SOURCE_DIR}/tests/cmake/fmt_version_metadata_guard
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFmtVersionMetadataGuard.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_mock_long_domain_outputs
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_mock_long_domain_outputs
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMockLongDomainOutputs.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_mock_long_domain_outputs APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_scan_include_clang_dir_append
    ${PROJECT_SOURCE_DIR}/tests/cmake/scan_include_clang_dir_append
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckScanIncludeClangDirAppend.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_scan_include_clang_dir_append APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_without_import
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_without_import
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationWithoutImport.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_without_import APPEND PROPERTY LABELS "modules")

_gentest_project_check(cross_compile_emulator_serialization CheckCrossCompileEmulatorSerialization cmake)
# This check always runs. Its failure output can include the nested CTest skip expression.
set_property(TEST gentest_cross_compile_emulator_serialization PROPERTY SKIP_REGULAR_EXPRESSION "")

_gentest_project_check(cross_compile_exit_code_no_emulator CheckCrossCompileExitCodeNoEmulator cmake)

_gentest_project_check(missing_host_codegen_path CheckMissingHostCodegenPath cmake)

_gentest_project_check(coverage_workflow_serial_ctest CheckCoverageWorkflowSerialCtest cmake)

_gentest_project_check(coverage_report_script_contract CheckCoverageReportScriptContract contract)
set_property(TEST gentest_coverage_report_script_contract APPEND PROPERTY LABELS "contract" "docs")

_gentest_project_check(coverage_report_script_smoke CheckCoverageReportScriptSmoke contract)
set_property(TEST gentest_coverage_report_script_smoke APPEND PROPERTY LABELS "contract")

_gentest_project_check(coverage_hygiene_script_smoke CheckCoverageHygieneScriptSmoke contract)
set_property(TEST gentest_coverage_hygiene_script_smoke APPEND PROPERTY LABELS "contract")

_gentest_project_check(measured_report_compare_script_smoke CheckMeasuredReportCompareScript contract)
set_property(TEST gentest_measured_report_compare_script_smoke APPEND PROPERTY LABELS "contract")

_gentest_project_check(diagnostic_workflow_lanes CheckDiagnosticWorkflowLanes cmake)

_gentest_project_check(clang_tidy_script_contract CheckClangTidyScriptContract cmake)

_gentest_project_check(clang_tidy_arguments_materialization CheckClangTidyArgumentsMaterialization cmake)

_gentest_add_cmake_helper_test(
    gentest_tidy_context_lease
    ${PROJECT_SOURCE_DIR}/tests/cmake/tidy_context_lease
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckTidyContextLease.cmake
    cmake)

_gentest_project_check(workflow_action_versions CheckWorkflowActionVersions cmake)
