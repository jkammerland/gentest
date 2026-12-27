_gentest_add_cmake_helper_test(
    gentest_module_pcm_cache_isolation
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_pcm_cache_isolation
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModulePcmCacheIsolation.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_pcm_cache_isolation APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_module_registration_required
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_autodiscovery
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleAutoDiscovery.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_required APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationManifest.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_manifest APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_cross_primary
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_cross_primary
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationCrossPrimary.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_cross_primary APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_multi_config_module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_manifest
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationManifest.cmake
    "modules;codegen;multiconfig"
    "-DGENERATOR=Ninja Multi-Config")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_registration_mock_split
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_registration_mock_split
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleRegistrationMockSplit.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_registration_mock_split APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_multiline_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_multiline_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleMultilineDirectiveFailure.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_multiline_directives APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_same_line_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_same_line_directives
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleSameLineDirectives.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_same_line_directives APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleCppSource.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_cpp_source APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_module_cpp_source_in_tree_codegen
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleCppSource.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DNO_EXPLICIT_CODEGEN=ON)
set_property(TEST gentest_module_cpp_source_in_tree_codegen APPEND PROPERTY LABELS "modules;codegen")

gentest_add_fixture_prefix_test(
    CLANG
    gentest_module_name_literal_false_match
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleNameLiteralFalseMatch.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_name_literal_false_match APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_header_unit_import_preamble
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_header_unit_import_preamble
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleHeaderUnitImportPreamble.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_header_unit_import_preamble APPEND PROPERTY LABELS "modules")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_module_partition_import_shorthand
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_partition_import_shorthand
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModulePartitionImportShorthand.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_module_partition_import_shorthand APPEND PROPERTY LABELS "modules")

foreach(_generator IN ITEMS "Ninja" "Ninja Multi-Config")
    string(MAKE_C_IDENTIFIER "${_generator}" _id)
    string(TOLOWER "${_id}" _id)
    gentest_add_fixture_prefix_test(
        CLANG
        gentest_module_shared_source_${_id}
        ${PROJECT_SOURCE_DIR}/tests/cmake/module_shared_source
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleSharedSource.cmake
        "cmake;modules;codegen"
        "-DPROBE_GENERATOR=${_generator}")
    gentest_add_fixture_prefix_test(
        CLANG
        gentest_module_provider_scan_${_id}
        ${PROJECT_SOURCE_DIR}/tests/cmake/module_provider_scan
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckModuleProviderScan.cmake
        "cmake;modules"
        "-DPROBE_GENERATOR=${_generator}")
endforeach()

_gentest_add_cmake_helper_test(
    gentest_public_module_old_ninja_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/public_module_support_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleSupportFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DFALLBACK_MODE=old_ninja)
set_property(TEST gentest_public_module_old_ninja_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_public_module_missing_scan_deps_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/public_module_support_fallback
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleSupportFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DFALLBACK_MODE=missing_scan_deps)
set_property(TEST gentest_public_module_missing_scan_deps_fallback APPEND PROPERTY LABELS "modules")

_gentest_project_check(clang_scan_deps_program_resolution CheckClangScanDepsProgramResolution cmake)
set_property(TEST gentest_clang_scan_deps_program_resolution APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_clang_scan_deps_cached_override_isolation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckClangScanDepsProgramResolution.cmake
    "cmake;modules"
    -DGENTEST_CODEGEN_CLANG_SCAN_DEPS=${CMAKE_CURRENT_BINARY_DIR}/inherited-codegen-scanner
    -DCMAKE_CXX_COMPILER_CLANG_SCAN_DEPS=${CMAKE_CURRENT_BINARY_DIR}/inherited-target-scanner)

_gentest_project_check(module_fixture_compiler_resolution CheckModuleFixtureCompilerResolution cmake)
set_property(TEST gentest_module_fixture_compiler_resolution APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_public_module_gcc_version_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleGccVersionFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_public_module_gcc_version_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_public_module_gcc_tsan_fallback
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleGccTsanFallback.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_public_module_gcc_tsan_fallback APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_imported_module_runtime
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckImportedModuleRuntime.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_imported_module_runtime APPEND PROPERTY LABELS "modules")

# Reuse the module fixture package when its toolchain is compatible. Both public
# surface checks bring the main host tool; installed-tool consumers still upgrade
# the shared producer when package tests are enabled.
gentest_fixture_prefix_package_args(_gentest_public_module_package_args MODULES)
if(_gentest_public_module_package_args)
    gentest_register_package_fixture(_gentest_public_module_fixture _gentest_public_module_producer_root
        "${PROJECT_SOURCE_DIR}" ${_gentest_public_module_package_args})
else()
    set(_gentest_public_module_producer_root "${CMAKE_CURRENT_BINARY_DIR}/pmp")
    foreach(_gentest_phase IN ITEMS SETUP CLEANUP)
        string(TOLOWER "${_gentest_phase}" _gentest_phase_lower)
        _gentest_add_cmake_helper_test(
            gentest_public_module_producer_${_gentest_phase_lower}
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/PublicModuleProducerFixture.cmake
            modules
            -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
            -DBUILD_ROOT=${_gentest_public_module_producer_root}
            -DPUBLIC_MODULE_PRODUCER_PHASE=${_gentest_phase})
    endforeach()
    set_tests_properties(gentest_public_module_producer_setup PROPERTIES FIXTURES_SETUP gentest_public_module_producer)
    set_tests_properties(gentest_public_module_producer_cleanup PROPERTIES FIXTURES_CLEANUP gentest_public_module_producer)
    set(_gentest_public_module_fixture gentest_public_module_producer)
endif()

_gentest_add_cmake_helper_test(
    gentest_public_module_surface
    ${PROJECT_SOURCE_DIR}/tests/cmake/public_module_surface
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPublicModuleSurface.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
set_property(TEST gentest_public_module_surface APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_codegen_public_module_imports
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenPublicModuleImports.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
set_property(TEST gentest_codegen_public_module_imports APPEND PROPERTY LABELS "codegen")
set_tests_properties(gentest_public_module_surface gentest_codegen_public_module_imports PROPERTIES
    FIXTURES_REQUIRED "${_gentest_public_module_fixture}")
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux" AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.5 AND NOT CMAKE_CROSSCOMPILING)
    _gentest_add_cmake_helper_test(
        gentest_shared_registration
        ${PROJECT_SOURCE_DIR}/tests/cmake/shared_registration
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSharedRegistration.cmake
        modules
        -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
    set_tests_properties(gentest_shared_registration PROPERTIES FIXTURES_REQUIRED "${_gentest_public_module_fixture}")

    foreach(_mode IN ITEMS headers sources modules)
        _gentest_add_cmake_helper_test(
            gentest_registration_lifecycle_${_mode}
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRegistrationLifecycle.cmake
            codegen
            -DMODE=${_mode}
            -DPUBLIC_MODULE_PRODUCER_ROOT=${_gentest_public_module_producer_root})
        set_tests_properties(gentest_registration_lifecycle_${_mode} PROPERTIES FIXTURES_REQUIRED "${_gentest_public_module_fixture}")
    endforeach()
endif()
unset(_gentest_public_module_package_args)
unset(_gentest_public_module_fixture)
unset(_gentest_public_module_producer_root)
unset(_gentest_phase)
unset(_gentest_phase_lower)

_gentest_add_cmake_helper_test(
    gentest_codegen_compile_command_macro_scan
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCompileCommandMacroScan.cmake
    modules
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_compile_command_macro_scan APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    CLANG
    gentest_codegen_additive_main_discovery
    ${PROJECT_SOURCE_DIR}/tests/cmake/wrapped_main_discovery
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckWrappedMainDiscovery.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_additive_main_discovery APPEND PROPERTY LABELS "codegen")

_gentest_add_cmake_helper_test(
    gentest_codegen_synthetic_compile_context
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckSyntheticCompileContext.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR})
set_property(TEST gentest_codegen_synthetic_compile_context APPEND PROPERTY LABELS "codegen")

foreach(_gentest_driver_mode IN ITEMS g++ cl)
    set(_gentest_driver_suffix "")
    if(_gentest_driver_mode STREQUAL "cl")
        set(_gentest_driver_suffix "_clang_cl")
    endif()
    _gentest_add_cmake_helper_test(
        gentest_codegen_compile_command_delimiter${_gentest_driver_suffix}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenCompileCommandDelimiter.cmake
        cmake
        -DDRIVER_MODE=${_gentest_driver_mode})
    set_property(TEST gentest_codegen_compile_command_delimiter${_gentest_driver_suffix} APPEND PROPERTY LABELS "codegen")

    _gentest_add_cmake_helper_test(
        gentest_codegen_fallback_header_semantics${_gentest_driver_suffix}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFallbackHeaderSemantics.cmake
        cmake
        -DDRIVER_MODE=${_gentest_driver_mode})
    set_property(TEST gentest_codegen_fallback_header_semantics${_gentest_driver_suffix} APPEND PROPERTY LABELS "codegen")

    _gentest_add_cmake_helper_test(
        gentest_codegen_function_body_diagnostics${_gentest_driver_suffix}
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckFunctionBodyDiagnostics.cmake
        cmake
        -DDRIVER_MODE=${_gentest_driver_mode})
    set_property(TEST gentest_codegen_function_body_diagnostics${_gentest_driver_suffix} APPEND PROPERTY LABELS "codegen")
endforeach()
unset(_gentest_driver_suffix)
unset(_gentest_driver_mode)
