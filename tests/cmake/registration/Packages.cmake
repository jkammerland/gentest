_gentest_project_check(qemu_workflow_presets CheckQemuWorkflowPresets cmake)

_gentest_project_check(qemu_toolchain_runtime_root_derivation CheckQemuToolchainRuntimeRootDerivation cmake)

_gentest_project_check(package_workflow_preset CheckPackageWorkflowPreset cmake)
set_property(TEST gentest_package_workflow_preset APPEND PROPERTY LABELS "package")

_gentest_project_check(vcpkg_manifest_metadata CheckVcpkgManifestMetadata cmake)
set_property(TEST gentest_vcpkg_manifest_metadata APPEND PROPERTY LABELS "package")

_gentest_add_cmake_helper_test(
    gentest_package_consumer_workdir_isolation
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumerWorkdirIsolation.cmake
    package
    -DPACKAGE_NAME=${PROJECT_NAME})
set_property(TEST gentest_package_consumer_workdir_isolation APPEND PROPERTY LABELS "modules")

_gentest_add_cmake_helper_test(
    gentest_package_consumer_executable_path
    ${PROJECT_SOURCE_DIR}
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumerExecutablePath.cmake
    package
    -DPACKAGE_NAME=${PROJECT_NAME})
set_property(TEST gentest_package_consumer_executable_path APPEND PROPERTY LABELS "modules")

_gentest_project_check(package_config_mapping CheckPackageConfigMapping cmake)
set_property(TEST gentest_package_config_mapping APPEND PROPERTY LABELS "package")

option(GENTEST_ENABLE_PACKAGE_TESTS "Enable install + find_package consumer smoke test (FetchContent)" OFF)
if(GENTEST_ENABLE_PACKAGE_TESTS)
    if(GENTEST_BUILD_CODEGEN AND NOT CMAKE_CROSSCOMPILING AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.3)
        _gentest_add_cmake_helper_test(
            gentest_host_tools_sbom
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckHostToolsSbom.cmake
            package)
    endif()

    if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING)
        _gentest_add_cmake_helper_test(
            gentest_relocated_shared_fmt_codegen
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckRelocatedSharedFmtCodegen.cmake
            package)
    endif()

    gentest_package_test_producer_args(
        _gentest_package_test_config
        _gentest_package_test_compiler_args
        _gentest_package_test_module_compiler_args)

    set(_gentest_include_only_package_args
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DPACKAGE_TEST_USE_MODULES=OFF
        ${_gentest_package_test_compiler_args})
    _gentest_add_cmake_helper_test(
        gentest_package_consumer_include_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_BUILD_EXAMPLES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_include_only_package_args})
    set_property(TEST gentest_package_consumer_include_only APPEND PROPERTY LABELS "examples")

    if(TARGET gentest_supervise)
        # The relocated consumer uses both host tools from the shared installation.
        gentest_register_package_fixture(_gentest_supervision_fixture _gentest_supervision_root
            "${PROJECT_SOURCE_DIR}" ${_gentest_include_only_package_args} -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF)
        _gentest_add_cmake_helper_test(
            gentest_package_process_supervision
            ${PROJECT_SOURCE_DIR}/tests/downstream/process_supervision
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstalledProcessSupervision.cmake
            package
            ${_gentest_include_only_package_args}
            "-DPACKAGE_PRODUCER_ROOT=${_gentest_supervision_root}")
        set_tests_properties(gentest_package_process_supervision PROPERTIES FIXTURES_REQUIRED "${_gentest_supervision_fixture}")
    endif()

    _gentest_add_cmake_helper_test(
        gentest_package_install_layout
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageInstallLayout.cmake
        package
        -DBUILD_CONFIG=${_gentest_package_test_config})

    # GENTEST_USE_INSTALLED_PACKAGE_HELPER configures against an installed target_install_package.
    _gentest_add_cmake_helper_test(
        gentest_package_installed_helper
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckInstalledPackageHelper.cmake
        package)

    _gentest_add_cmake_helper_test(
        gentest_third_party_mock_package_consumers
        ${PROJECT_SOURCE_DIR}/tests/cmake/third_party_mock_consumers
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckThirdPartyMockConsumers.cmake
        package
        -DUSE_INSTALLED_GENTEST=ON
        -DREQUIRE_REAL_CONSUMERS=${GENTEST_REQUIRE_THIRD_PARTY_MOCK_CONSUMERS}
        -DREQUIRE_TROMPELOEIL_CONSUMER=${GENTEST_REQUIRE_TROMPELOEIL_MOCK_CONSUMER}
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_legacy_detail_contract
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumerLegacyDetailContract.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_include_only_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_runtime_only_include_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=runtime_only
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_runtime_only_include_only_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=runtime_only
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_double_include_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=double
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_double_include_only_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=double
        -DPACKAGE_TEST_USE_MODULES=OFF
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_compiler_args})

    _gentest_add_cmake_helper_test(
        gentest_package_consumer
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_BUILD_EXAMPLES=ON
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer APPEND PROPERTY LABELS "examples" "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_native_codegen
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=OFF
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_native_codegen APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_runtime_only
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=runtime_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_runtime_only APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_double
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DBUILD_CONFIG=${_gentest_package_test_config}
        -DCONSUMER_LINK_MODE=double
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_double APPEND PROPERTY LABELS "modules")

    _gentest_add_cmake_helper_test(
        gentest_package_consumer_relwithdebinfo_exact_config
        ${PROJECT_SOURCE_DIR}
        ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
        package
        -DPACKAGE_NAME=${PROJECT_NAME}
        -DCONSUMER_LINK_MODE=main_only
        -DPACKAGE_TEST_USE_MODULES=ON
        -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
        -DBUILD_TYPE=RelWithDebInfo
        -DBUILD_CONFIG=RelWithDebInfo
        ${_gentest_package_test_module_compiler_args})
    set_property(TEST gentest_package_consumer_relwithdebinfo_exact_config APPEND PROPERTY LABELS "modules" "package")

    # Windows validation has one native configuration: RelWithDebInfo.
    # MinSizeRel remains exercised on Linux/macOS without relabelling a build.
    if(NOT WIN32)
        _gentest_add_cmake_helper_test(
            gentest_package_consumer_minsizerel_exact_config
            ${PROJECT_SOURCE_DIR}
            ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
            package
            -DPACKAGE_NAME=${PROJECT_NAME}
            -DCONSUMER_LINK_MODE=main_only
            -DPACKAGE_TEST_USE_MODULES=ON
            -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
            -DBUILD_TYPE=MinSizeRel
            -DBUILD_CONFIG=MinSizeRel
            ${_gentest_package_test_module_compiler_args})
        set_property(TEST gentest_package_consumer_minsizerel_exact_config APPEND PROPERTY LABELS "modules" "package")
    endif()

    if(UNIX AND NOT APPLE)
        find_program(_gentest_package_test_gcc NAMES gcc)
        find_program(_gentest_package_test_gxx NAMES g++)
        if(_gentest_package_test_gcc AND _gentest_package_test_gxx)
            _gentest_add_cmake_helper_test(
                gentest_package_consumer_gcc
                ${PROJECT_SOURCE_DIR}
                ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckPackageConsumer.cmake
                package
                -DPACKAGE_NAME=${PROJECT_NAME}
                -DBUILD_CONFIG=${_gentest_package_test_config}
                -DCONSUMER_LINK_MODE=main_only
                -DPACKAGE_TEST_USE_MODULES=ON
                -DPACKAGE_TEST_INJECT_CODEGEN_EXECUTABLE=ON
                -DPACKAGE_TEST_C_COMPILER=${_gentest_package_test_gcc}
                -DPACKAGE_TEST_CXX_COMPILER=${_gentest_package_test_gxx})
            set_property(TEST gentest_package_consumer_gcc APPEND PROPERTY LABELS "modules")
        endif()
        unset(_gentest_package_test_gcc)
        unset(_gentest_package_test_gxx)
    endif()

    unset(_gentest_package_test_config)
    unset(_gentest_package_test_compiler_args)
    unset(_gentest_package_test_module_compiler_args)
endif()
