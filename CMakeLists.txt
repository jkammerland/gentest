cmake_minimum_required(VERSION 3.31)
project(gentest
    VERSION 2.8.0
    DESCRIPTION "C++20 testing framework with annotation-driven code generation"
    HOMEPAGE_URL "https://github.com/jkammerland/gentest"
    LANGUAGES C CXX)
set(gentest_SPDX_LICENSE "BSL-1.0")

set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Test executables in this repo are built as C++20 by default, but can be
# upgraded to C++23 to validate codegen + build wiring under newer language
# modes.
set(GENTEST_TEST_CXX_STANDARD "20" CACHE STRING "C++ standard used to build gentest's test executables (20 or 23).")
set_property(CACHE GENTEST_TEST_CXX_STANDARD PROPERTY STRINGS 20 23)

# Do not materialize implicit compiler include directories into the real build
# flags. That can break compiler-driven module dependency scanning on some
# Clang/libstdc++ toolchains. gentest_codegen already falls back to
# CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES directly when it needs system include
# visibility for compile_commands-driven analysis.

# Keep compile_commands.json free of experimental C++ modules flags so that
# external tools (clangd, static analyzers) don't choke on unknown options.
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(CMAKE_EXPERIMENTAL_CXX_MODULE_DYNDEP 0)

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

# CI and local fixture builds can share compiler results while keeping their
# CMake targets and generated artifacts independent. The environment default
# also reaches nested source builds without changing installed package inputs.
option(GENTEST_TEST_COMPILER_CACHE "Use ccache for Unix test and fixture builds" "$ENV{GENTEST_TEST_COMPILER_CACHE}")
include(GentestTestCompilerCache)
if(GENTEST_TEST_COMPILER_CACHE)
    gentest_enable_test_compiler_cache()
endif()

include(GentestDependencies)
include(GentestCompilerChecks)
include(GentestPublicModules)

# The maintainer tidy presets must use the same LLVM policy as CI and shell lint.
option(gentest_ENABLE_CLANG_TIDY_CMAKE "Enable repository clang-tidy analysis" OFF)
if(gentest_ENABLE_CLANG_TIDY_CMAKE)
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    set(_gentest_tidy_command ${CMAKE_CXX_CLANG_TIDY})
    set(_gentest_tidy_override "")
    if(_gentest_tidy_command)
        list(POP_FRONT _gentest_tidy_command _gentest_tidy_override)
        if(_gentest_tidy_override STREQUAL "clang-tidy")
            set(_gentest_tidy_override "")
        endif()
    endif()
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/scripts/llvm_tools.py"
            resolve clang-tidy "${_gentest_tidy_override}"
        RESULT_VARIABLE _gentest_tidy_rc
        OUTPUT_VARIABLE _gentest_tidy_binary
        ERROR_VARIABLE _gentest_tidy_error
        OUTPUT_STRIP_TRAILING_WHITESPACE)
    if(NOT _gentest_tidy_rc EQUAL 0)
        message(FATAL_ERROR "${_gentest_tidy_error}")
    endif()
    list(PREPEND _gentest_tidy_command "${_gentest_tidy_binary}")
    set(CMAKE_CXX_CLANG_TIDY "${_gentest_tidy_command}")
endif()

option(${PROJECT_NAME}_INSTALL "Install ${PROJECT_NAME} configuration" OFF)
option(${PROJECT_NAME}_BUILD_TESTING "Build the testing tree" OFF)
option(GENTEST_ENABLE_CPS "Install experimental Common Package Specification metadata (requires CMake 4.3+)" OFF)
option(GENTEST_ENABLE_SBOM "Install experimental SPDX 3.0.1 SBOM metadata (requires CMake 4.3+)" OFF)
option(GENTEST_USE_INSTALLED_PACKAGE_HELPER "Use a normally installed packaging helper instead of the bundled copy" OFF)
option(GENTEST_REQUIRE_PACKAGE_SIGNING "Fail package configuration unless a GPG signing key is provided" OFF)
option(GENTEST_RELEASE_HOST_DEVELOPER_KIT "Label CPack output as the transitional host-bound developer kit" OFF)
set(GENTEST_GPG_SIGNING_KEY "" CACHE STRING "GPG fingerprint or key ID used to sign release packages")
set(GENTEST_GPG_PASSPHRASE_FILE "" CACHE FILEPATH "Optional file containing the GPG signing-key passphrase")
if(GENTEST_USE_BOOST_JSON)
    message(DEPRECATION
        "GENTEST_USE_BOOST_JSON is no longer used: the Allure writer is always built and no longer needs Boost.JSON.")
endif()
set(GENTEST_ENABLE_PUBLIC_MODULES "OFF" CACHE STRING "Enable gentest's public C++ module interfaces (AUTO, ON, or OFF)")
set_property(CACHE GENTEST_ENABLE_PUBLIC_MODULES PROPERTY STRINGS AUTO ON OFF)

gentest_ensure_fmt()
gentest_require_std_stop_token()

if(GENTEST_ENABLE_CPS)
    if(CMAKE_VERSION VERSION_LESS 4.3)
        message(FATAL_ERROR "GENTEST_ENABLE_CPS=ON requires CMake 4.3 or newer")
    endif()
    if(NOT DEFINED CMAKE_EXPERIMENTAL_EXPORT_PACKAGE_DEPENDENCIES
       OR CMAKE_EXPERIMENTAL_EXPORT_PACKAGE_DEPENDENCIES STREQUAL "")
        message(FATAL_ERROR
            "GENTEST_ENABLE_CPS=ON requires CMAKE_EXPERIMENTAL_EXPORT_PACKAGE_DEPENDENCIES to use this CMake version's activation value")
    endif()

    _gentest_resolve_fmt_target(_gentest_cps_fmt_target)
    set_property(TARGET "${_gentest_cps_fmt_target}" PROPERTY EXPORT_FIND_PACKAGE_NAME fmt)
    set(GENTEST_FMT_LINK_TARGET fmt::fmt)
    unset(_gentest_cps_fmt_target)
else()
    set(GENTEST_FMT_LINK_TARGET gentest::fmt_dependency)
endif()

if(NOT GENTEST_ENABLE_PUBLIC_MODULES MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "GENTEST_ENABLE_PUBLIC_MODULES must be AUTO, ON, or OFF")
endif()

gentest_detect_public_module_support(_gentest_public_modules_supported _gentest_public_modules_reason)
if(GENTEST_ENABLE_PUBLIC_MODULES STREQUAL "OFF")
    set(_gentest_public_modules_enabled OFF)
    set(_gentest_public_modules_status "disabled explicitly by GENTEST_ENABLE_PUBLIC_MODULES=OFF")
elseif(GENTEST_ENABLE_PUBLIC_MODULES STREQUAL "ON")
    if(NOT _gentest_public_modules_supported)
        message(FATAL_ERROR
            "GENTEST_ENABLE_PUBLIC_MODULES=ON was requested, but the current toolchain cannot support gentest's public modules: ${_gentest_public_modules_reason}")
    endif()
    set(_gentest_public_modules_enabled ON)
    set(_gentest_public_modules_status "enabled explicitly by GENTEST_ENABLE_PUBLIC_MODULES=ON")
elseif(_gentest_public_modules_supported)
    set(_gentest_public_modules_enabled ON)
    set(_gentest_public_modules_status "enabled automatically")
else()
    set(_gentest_public_modules_enabled OFF)
    set(_gentest_public_modules_status "disabled automatically: ${_gentest_public_modules_reason}")
endif()

set(GENTEST_PUBLIC_MODULES_TOOLCHAIN_SUPPORTED "${_gentest_public_modules_supported}" CACHE INTERNAL
    "Whether the active generator/compiler can support gentest's public module interfaces" FORCE)
set(GENTEST_PUBLIC_MODULES_ENABLED "${_gentest_public_modules_enabled}" CACHE INTERNAL
    "Whether gentest exports its public module interfaces in this build" FORCE)
set(GENTEST_PUBLIC_MODULES_DISABLED_REASON "${_gentest_public_modules_reason}" CACHE INTERNAL
    "Why gentest's public module interfaces are unavailable in this build" FORCE)
message(STATUS "gentest: public named modules ${_gentest_public_modules_status}")

if(CMAKE_CROSSCOMPILING)
    set(_gentest_build_codegen_default OFF)
else()
    set(_gentest_build_codegen_default "${${PROJECT_NAME}_BUILD_TESTING}")
    if(${PROJECT_NAME}_INSTALL)
        set(_gentest_build_codegen_default ON)
    endif()
endif()
option(GENTEST_BUILD_CODEGEN "Build the gentest code generator tool (gentest_codegen)" "${_gentest_build_codegen_default}")
unset(_gentest_build_codegen_default)

# Runtime-only installs use an explicitly selected host tool in their consumers.
# Native installs still build and install codegen by default.
if(${PROJECT_NAME}_INSTALL)
    include(GNUInstallDirs)
    if(NOT GENTEST_BUILD_CODEGEN)
        message(STATUS "gentest: installing runtime without codegen; consumers must select a host tool")
    endif()
endif()

if(GENTEST_BUILD_CODEGEN)
    add_subdirectory(tools)
endif()
include(GentestCodegen)
find_package(Threads REQUIRED)
add_subdirectory(src)
if(NOT CMAKE_CROSSCOMPILING AND (WIN32 OR UNIX))
    add_library(gentest_process STATIC tools/supervise/process.cpp)
    add_library(gentest::process ALIAS gentest_process)
    set_target_properties(gentest_process PROPERTIES EXPORT_NAME process POSITION_INDEPENDENT_CODE ON
        SPDX_LICENSE "${gentest_SPDX_LICENSE}")
    target_compile_features(gentest_process PUBLIC cxx_std_20)
    target_link_libraries(gentest_process PUBLIC Threads::Threads)
    target_sources(gentest_process PUBLIC FILE_SET public_headers TYPE HEADERS
        BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/process.h)

    # Discovery runs the supervisor on the build host, even when the test itself needs an emulator.
    add_subdirectory(tools/supervise)
endif()
if(TARGET gentest_notifications_native AND gentest_BUILD_TESTING)
    add_subdirectory(examples/notifications)
endif()

# The harness needs exceptions and process calls that musl and older C libraries lack.
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    include(CheckCXXSourceCompiles)
    set(CMAKE_REQUIRED_LIBRARIES Threads::Threads)
    check_cxx_source_compiles([[
        #include <csignal>
        #include <linux/close_range.h>
        #include <pthread.h>
        #include <spawn.h>
        #include <sys/mman.h>
        #include <sys/syscall.h>

        int main() {
            posix_spawn_file_actions_t actions;
            pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
            timespec limit{};
            try {
                return posix_spawn_file_actions_addclosefrom_np(&actions, 3) + pthread_mutex_clocklock(&mutex, CLOCK_MONOTONIC, &limit) +
                       SYS_pidfd_open + SYS_pidfd_send_signal + SYS_close_range + static_cast<int>(CLOSE_RANGE_CLOEXEC) +
                       memfd_create("", MFD_CLOEXEC | MFD_ALLOW_SEALING);
            } catch (...) { return 1; }
        }
    ]] GENTEST_HARNESS_SUPPORTED)
    unset(CMAKE_REQUIRED_LIBRARIES)
else()
    set(GENTEST_HARNESS_SUPPORTED OFF)
endif()

option(GENTEST_BUILD_HARNESS "Build the Linux network harness" "${GENTEST_HARNESS_SUPPORTED}")
option(GENTEST_ENABLE_HARNESS_TESTS "Test the network harness; needs unprivileged user namespaces" OFF)
option(GENTEST_BUILD_RING_EXAMPLE "Build the Boost.Asio UDP ring example" OFF)
if(GENTEST_BUILD_HARNESS)
    if(NOT GENTEST_HARNESS_SUPPORTED)
        message(FATAL_ERROR "GENTEST_BUILD_HARNESS=ON requires Linux, C++ exceptions and glibc 2.34 or newer")
    endif()
    add_subdirectory(src/harness)
elseif(GENTEST_ENABLE_HARNESS_TESTS OR GENTEST_BUILD_RING_EXAMPLE)
    message(FATAL_ERROR "The harness tests and the ring example require GENTEST_BUILD_HARNESS=ON")
endif()
if(GENTEST_ENABLE_HARNESS_TESTS OR GENTEST_BUILD_RING_EXAMPLE)
    enable_testing()
endif()
if(GENTEST_ENABLE_HARNESS_TESTS)
    add_subdirectory(tests/harness)
endif()
if(GENTEST_BUILD_RING_EXAMPLE)
    add_subdirectory(examples/udp_ring)
endif()

if(${PROJECT_NAME}_INSTALL)
    # This helper runs in CMake on the host, outside any target sysroot.
    if(GENTEST_USE_INSTALLED_PACKAGE_HELPER)
        find_package(target_install_package 7.5 CONFIG REQUIRED)
    else()
        set(_gentest_target_install_package_root "${PROJECT_SOURCE_DIR}/third_party/target_install_package")
        find_package(target_install_package 7.5.0 EXACT CONFIG REQUIRED
            PATHS "${_gentest_target_install_package_root}"
            NO_DEFAULT_PATH
            NO_CMAKE_FIND_ROOT_PATH)
    endif()
    set(_gentest_fmt_public_dependency "fmt ${GENTEST_FMT_VERSION} EXACT CONFIG REQUIRED")

    # Imported module BMIs must use the same CRT as the installed carrier.
    set(_gentest_module_runtime_hook)
    if(GENTEST_PUBLIC_MODULES_ENABLED AND WIN32
       AND (MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC"))
        include(GentestModuleRuntime)
        set(_gentest_module_runtime_hook "${PROJECT_BINARY_DIR}/GentestImportedModuleRuntime.cmake")
        gentest_configure_module_runtime(${PROJECT_NAME} "${_gentest_module_runtime_hook}")
    endif()

    set(_gentest_package_metadata_args)
    if(GENTEST_ENABLE_CPS)
        list(APPEND _gentest_package_metadata_args
            CPS
            CPS_PACKAGE_NAME "${PROJECT_NAME}"
            CPS_DESTINATION "share/cps/${PROJECT_NAME}"
            CPS_VERSION "${PROJECT_VERSION}"
            CPS_COMPAT_VERSION "${PROJECT_VERSION_MAJOR}.0.0"
            CPS_VERSION_SCHEMA "simple"
            CPS_DEFAULT_TARGETS "${PROJECT_NAME}"
            CPS_LICENSE "${gentest_SPDX_LICENSE}"
            CPS_DEFAULT_LICENSE "${gentest_SPDX_LICENSE}"
            CPS_DESCRIPTION "${PROJECT_DESCRIPTION}"
            CPS_HOMEPAGE_URL "${PROJECT_HOMEPAGE_URL}")
    endif()
    if(GENTEST_ENABLE_SBOM)
        if(CMAKE_VERSION VERSION_LESS 4.3)
            message(FATAL_ERROR "GENTEST_ENABLE_SBOM=ON requires CMake 4.3 or newer")
        endif()
        list(APPEND _gentest_package_metadata_args
            SBOM
            SBOM_NAME "${PROJECT_NAME}"
            SBOM_DESTINATION "share/sbom/${PROJECT_NAME}"
            SBOM_VERSION "${PROJECT_VERSION}"
            SBOM_LICENSE "${gentest_SPDX_LICENSE}"
            SBOM_DESCRIPTION "${PROJECT_DESCRIPTION}"
            SBOM_HOMEPAGE_URL "${PROJECT_HOMEPAGE_URL}")
    endif()

    if(TARGET gentest_process)
        target_install_package(gentest_process
            EXPORT_NAME ${PROJECT_NAME}
            PUBLIC_DEPENDENCIES "Threads"
            ${_gentest_package_metadata_args})
    endif()
    if(TARGET gentest_udp_relay)
        target_install_package(gentest_udp_relay
            EXPORT_NAME ${PROJECT_NAME}
            PUBLIC_DEPENDENCIES "Threads"
            ${_gentest_package_metadata_args})
    endif()

    # Export standalone notifications alongside the runtime without imposing a runtime dependency.
    target_install_package(gentest_notifications
        EXPORT_NAME ${PROJECT_NAME}
        ${_gentest_package_metadata_args})
    if(TARGET gentest_notifications_linux)
        target_install_package(gentest_notifications_linux
            EXPORT_NAME ${PROJECT_NAME}
            PUBLIC_DEPENDENCIES "Threads"
            ${_gentest_package_metadata_args})
    endif()

    if(TARGET gentest_notifications_native)
        target_install_package(gentest_notifications_native
            EXPORT_NAME ${PROJECT_NAME}
            PUBLIC_DEPENDENCIES "Threads"
            ${_gentest_package_metadata_args})
    endif()

    if(TARGET gentest_harness)
        foreach(_gentest_harness_library IN ITEMS gentest_harness_client gentest_harness)
            target_install_package(${_gentest_harness_library}
                EXPORT_NAME ${PROJECT_NAME}
                PUBLIC_DEPENDENCIES "Threads"
                ${_gentest_package_metadata_args})
        endforeach()

        # Sessions run it by path, so it doesn't belong on PATH. It has its own
        # export because CPS can't describe an executable before CMake 4.5.
        set(_gentest_harness_libexec "${CMAKE_INSTALL_LIBEXECDIR}/${PROJECT_NAME}")
        install(TARGETS gentest_harness_supervisor EXPORT gentest-harness
            RUNTIME DESTINATION "${_gentest_harness_libexec}" COMPONENT Development)
        install(EXPORT gentest-harness NAMESPACE gentest:: FILE gentestHarnessTargets.cmake
            DESTINATION "${CMAKE_INSTALL_DATADIR}/cmake/${PROJECT_NAME}" COMPONENT Development)
    endif()

    # Export a single 'gentest' package that contains both the interface target and the runtime library.
    target_install_package(gentest_runtime
        EXPORT_NAME ${PROJECT_NAME}
        PUBLIC_DEPENDENCIES "${_gentest_fmt_public_dependency}"
        ${_gentest_package_metadata_args})
    target_install_package(gentest_main
        EXPORT_NAME ${PROJECT_NAME}
        PUBLIC_DEPENDENCIES "${_gentest_fmt_public_dependency}"
        ${_gentest_package_metadata_args})
    target_install_package(${PROJECT_NAME}
        EXPORT_NAME ${PROJECT_NAME}
        CONFIG_TEMPLATE "${PROJECT_SOURCE_DIR}/cmake/gentestConfig.cmake.in"
        INCLUDE_ON_FIND_PACKAGE
            "${PROJECT_SOURCE_DIR}/cmake/GentestFmtDependency.cmake"
            "${PROJECT_SOURCE_DIR}/cmake/GentestCodegen.cmake"
            ${_gentest_module_runtime_hook}
        PUBLIC_DEPENDENCIES "${_gentest_fmt_public_dependency}"
        ${_gentest_package_metadata_args})

    if(TARGET gentest_supervise)
        install(TARGETS gentest_supervise EXPORT gentest-tools
            RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR} COMPONENT Development)
    endif()
    if(TARGET gentest_harness_supervisor)
        install(TARGETS gentest_harness_supervisor EXPORT gentest-tools
            RUNTIME DESTINATION "${_gentest_harness_libexec}" COMPONENT Development)
    endif()
    if(GENTEST_ENABLE_SBOM AND (TARGET gentest_codegen OR TARGET gentest_supervise OR TARGET gentest_harness_supervisor))
        # The export and license keywords changed as install(SBOM) matured.
        set(_gentest_sbom_exports EXPORTS)
        if(CMAKE_VERSION VERSION_LESS 4.4)
            set(_gentest_sbom_exports EXPORT)
        endif()
        set(_gentest_sbom_license LICENSE)
        if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
            set(_gentest_sbom_license DATA_LICENSE)
        endif()
        install(SBOM gentest-tools
            ${_gentest_sbom_exports} gentest-tools
            NO_PROJECT_METADATA
            DESTINATION "share/sbom/${PROJECT_NAME}"
            VERSION "${PROJECT_VERSION}"
            ${_gentest_sbom_license} "${gentest_SPDX_LICENSE}"
            DESCRIPTION "Gentest tools"
            HOMEPAGE_URL "${PROJECT_HOMEPAGE_URL}")
    endif()

    set(_gentest_codegen_dir "${CMAKE_INSTALL_DATADIR}/cmake/gentest/gentest")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/cmake/gentest/"
        DESTINATION "${_gentest_codegen_dir}" COMPONENT Development
        FILES_MATCHING PATTERN "*.cmake")

    # Export the module separately so only generated importers pull it in.
    # CMake shares its BMI and the archive supplies the module initializer.
    if(GENTEST_PUBLIC_MODULES_ENABLED AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
       AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 21)
        add_library(gentest_registration STATIC)
        set_target_properties(gentest_registration PROPERTIES EXPORT_NAME registration
            SPDX_LICENSE "${gentest_SPDX_LICENSE}")
        target_link_libraries(gentest_registration PRIVATE gentest_runtime)
        target_sources(gentest_registration PUBLIC FILE_SET registration TYPE CXX_MODULES
            BASE_DIRS "${PROJECT_SOURCE_DIR}/cmake/gentest"
            FILES "${PROJECT_SOURCE_DIR}/cmake/gentest/registration.cppm")
        install(TARGETS gentest_registration EXPORT gentest
            ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}" COMPONENT Development
            FILE_SET registration DESTINATION "${_gentest_codegen_dir}" COMPONENT Development)
    else()
        install(FILES cmake/gentest/registration.cppm DESTINATION "${_gentest_codegen_dir}" COMPONENT Development)
    endif()
    # The installed helpers find their host tools relative to their own location.
    set(_gentest_layout_bindir "")
    if(IS_ABSOLUTE "${CMAKE_INSTALL_BINDIR}")
        set(_gentest_layout_bindir "${CMAKE_INSTALL_BINDIR}")
    elseif(IS_ABSOLUTE "${CMAKE_INSTALL_DATADIR}")
        # A fixed data directory need not share the prefix of the binaries.
        set(_gentest_layout_bindir "${CMAKE_INSTALL_FULL_BINDIR}")
    else()
        cmake_path(RELATIVE_PATH CMAKE_INSTALL_BINDIR
            BASE_DIRECTORY "${CMAKE_INSTALL_DATADIR}/cmake/gentest/gentest"
            OUTPUT_VARIABLE _gentest_layout_bindir)
        set(_gentest_layout_bindir "\${CMAKE_CURRENT_LIST_DIR}/${_gentest_layout_bindir}")
    endif()
    file(CONFIGURE OUTPUT "${PROJECT_BINARY_DIR}/GentestInstallLayout.cmake" CONTENT [=[
# Generated by gentest's install rules; read by gentest/CodegenToolchain.cmake.
set(_gentest_installed_tool_bindir "@_gentest_layout_bindir@")
]=] @ONLY)
    install(FILES "${PROJECT_BINARY_DIR}/GentestInstallLayout.cmake"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/cmake/gentest/gentest"
        RENAME InstallLayout.cmake
        COMPONENT Development)
    unset(_gentest_layout_bindir)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/xmake/"
        DESTINATION "${CMAKE_INSTALL_DATADIR}/gentest/xmake"
        COMPONENT Development)
    install(FILES
            "${PROJECT_SOURCE_DIR}/README.md"
            "${PROJECT_SOURCE_DIR}/third_party/licenses/NOTICE.txt"
        DESTINATION "share/doc/${PROJECT_NAME}"
        COMPONENT Development)

    if(GENTEST_RELEASE_HOST_DEVELOPER_KIT)
        if(NOT TARGET gentest_codegen)
            message(FATAL_ERROR "GENTEST_RELEASE_HOST_DEVELOPER_KIT=ON requires the gentest_codegen host tool")
        endif()
        gentest_get_llvm_package_major(_gentest_release_llvm_major LLVM)
        if(_gentest_release_llvm_major STREQUAL "")
            message(FATAL_ERROR "Release package metadata requires the LLVM major version used by gentest_codegen")
        endif()
        configure_file(
            "${PROJECT_SOURCE_DIR}/cmake/GentestReleaseArtifact.json.in"
            "${PROJECT_BINARY_DIR}/gentest-release-artifact.json"
            @ONLY)
        install(FILES "${PROJECT_BINARY_DIR}/gentest-release-artifact.json"
            DESTINATION "${CMAKE_INSTALL_DATADIR}/${PROJECT_NAME}"
            COMPONENT Development)
        set(_gentest_cpack_file_name
            "${PROJECT_NAME}-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}-llvm${_gentest_release_llvm_major}-host-developer-kit")
    else()
        set(_gentest_cpack_file_name "${PROJECT_NAME}-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
    endif()

    install(FILES "${PROJECT_SOURCE_DIR}/LICENSE"
        DESTINATION "share/licenses/${PROJECT_NAME}"
        COMPONENT Development)
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/docs/"
        DESTINATION "share/doc/${PROJECT_NAME}/docs"
        COMPONENT Development
        FILES_MATCHING
        PATTERN "*.md")
    install(DIRECTORY "${PROJECT_SOURCE_DIR}/third_party/licenses/"
        DESTINATION "share/licenses/${PROJECT_NAME}/third_party"
        COMPONENT Development
        FILES_MATCHING PATTERN "*.txt")

    set(_gentest_cpack_signing_args)
    if(GENTEST_GPG_SIGNING_KEY)
        list(APPEND _gentest_cpack_signing_args
            GPG_SIGNING_KEY "${GENTEST_GPG_SIGNING_KEY}"
            SIGNING_METHOD detached)
        if(GENTEST_GPG_PASSPHRASE_FILE)
            list(APPEND _gentest_cpack_signing_args
                GPG_PASSPHRASE_FILE "${GENTEST_GPG_PASSPHRASE_FILE}")
        endif()
    elseif(DEFINED ENV{GPG_SIGNING_KEY} AND NOT "$ENV{GPG_SIGNING_KEY}" STREQUAL "")
        list(APPEND _gentest_cpack_signing_args SIGNING_METHOD detached)
    elseif(GENTEST_REQUIRE_PACKAGE_SIGNING)
        message(FATAL_ERROR
            "GENTEST_REQUIRE_PACKAGE_SIGNING=ON requires GENTEST_GPG_SIGNING_KEY or the GPG_SIGNING_KEY environment variable")
    endif()

    export_cpack(
        PACKAGE_NAME "${PROJECT_NAME}"
        PACKAGE_VERSION "${PROJECT_VERSION}"
        PACKAGE_VENDOR "jkammerland"
        PACKAGE_DESCRIPTION "${PROJECT_DESCRIPTION}"
        PACKAGE_HOMEPAGE_URL "${PROJECT_HOMEPAGE_URL}"
        PACKAGE_LICENSE "${gentest_SPDX_LICENSE}"
        LICENSE_FILE "${PROJECT_SOURCE_DIR}/LICENSE"
        GENERATORS TGZ ZIP
        COMPONENTS Development
        DEFAULT_COMPONENTS Development
        GENERATE_CHECKSUMS ON
        ${_gentest_cpack_signing_args}
        ADDITIONAL_CPACK_VARS
            CPACK_ARCHIVE_COMPONENT_INSTALL OFF
            CPACK_PACKAGE_FILE_NAME "${_gentest_cpack_file_name}")
else()
    message(STATUS "Enable install of ${PROJECT_NAME} with -D${PROJECT_NAME}_INSTALL=ON")
endif()

if(${PROJECT_NAME}_BUILD_TESTING)
    include(CTest)
    enable_testing()
    find_package(Python3 COMPONENTS Interpreter REQUIRED)

    # Optional: libassert integration tests
    option(GENTEST_WITH_LIBASSERT "Enable libassert integration tests" OFF)
    option(GENTEST_LIBASSERT_FIND_PACKAGE "Use find_package(libassert) instead of FetchContent" OFF)
    option(GENTEST_WITH_LIBASSERT_NOEXCEPT_TESTS "Add a -fno-exceptions death test for libassert integration" OFF)
    if(GENTEST_WITH_LIBASSERT)
        if(GENTEST_LIBASSERT_FIND_PACKAGE)
            find_package(libassert CONFIG REQUIRED)
        else()
            include(FetchContent)
            FetchContent_Declare(
                libassert
                GIT_REPOSITORY https://github.com/jeremy-rifkin/libassert.git
                GIT_TAG main
            )
            FetchContent_MakeAvailable(libassert)
        endif()
    endif()

    add_custom_target(gentest_codegen_all)
    add_subdirectory(tests)
    add_subdirectory(tests/notifications)

    # Compile time benchmark targets
    add_custom_target(bench-compile
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/bench_compile.py
                --build-dir ${CMAKE_BINARY_DIR}
                --jobs 1
        USES_TERMINAL
        COMMENT "Benchmark compile times (generator + test targets). Clean-first by default")

    add_custom_target(bench-compile-no-clean
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/bench_compile.py
                --build-dir ${CMAKE_BINARY_DIR}
                --jobs 1
                --no-clean
        USES_TERMINAL
        COMMENT "Benchmark compile times without clean (incremental)")

    # Release benchmark (requires a configured release preset build dir)
    add_custom_target(bench-compile-release
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/bench_compile.py
                --preset release
                --jobs 1
        USES_TERMINAL
        COMMENT "Benchmark compile times for Release preset (generator + test targets)")

    add_custom_target(bench-compile-release-no-clean
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/bench_compile.py
                --preset release
                --jobs 1
                --no-clean
        USES_TERMINAL
        COMMENT "Benchmark compile times for Release preset without clean (incremental)")

    # Compare benchmark between Debug (current build dir) and Release preset
    add_custom_target(bench-compare
        COMMAND ${Python3_EXECUTABLE} ${PROJECT_SOURCE_DIR}/scripts/bench_compare.py
                --a-build-dir ${CMAKE_BINARY_DIR}
                --b-preset release
                --jobs 1
                --no-clean
        USES_TERMINAL
        COMMENT "Compare compile times: current build-dir (A) vs release preset (B)")
endif()

# Optional clang-tidy plugin (editor diagnostics) — default OFF
option(GENTEST_BUILD_TIDY_PLUGIN "Build gentest clang-tidy plugin" OFF)
if(GENTEST_BUILD_TIDY_PLUGIN)
    add_subdirectory(tools/tidy)
endif()
