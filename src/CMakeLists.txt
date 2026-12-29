add_library(${PROJECT_NAME} STATIC
    ${PROJECT_SOURCE_DIR}/src/gentest_anchor.cpp)

# Notification producers and deterministic monitoring do not need the test runtime.
add_library(gentest_notifications STATIC ${PROJECT_SOURCE_DIR}/src/notification.cpp)
add_library(gentest::notifications ALIAS gentest_notifications)
set_target_properties(gentest_notifications PROPERTIES EXPORT_NAME notifications POSITION_INDEPENDENT_CODE ON)
target_compile_features(gentest_notifications PUBLIC cxx_std_20)
target_include_directories(gentest_notifications PUBLIC
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include> "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")
target_sources(gentest_notifications PUBLIC FILE_SET public_headers TYPE HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES
        ${PROJECT_SOURCE_DIR}/include/gentest/notification.h
        ${PROJECT_SOURCE_DIR}/include/gentest/notifier.h)

if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    find_package(Threads REQUIRED)
    add_library(gentest_notifications_linux STATIC ${PROJECT_SOURCE_DIR}/src/notification_linux.cpp)
    add_library(gentest::notifications_linux ALIAS gentest_notifications_linux)
    set_target_properties(gentest_notifications_linux PROPERTIES EXPORT_NAME notifications_linux POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(gentest_notifications_linux PUBLIC gentest::notifications Threads::Threads)
    target_sources(gentest_notifications_linux PUBLIC FILE_SET public_headers TYPE HEADERS
        BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/notification_linux.h)
endif()

if(WIN32 OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
    find_package(Threads REQUIRED)
    add_library(gentest_notifications_native STATIC ${PROJECT_SOURCE_DIR}/src/notification_native.cpp)
    add_library(gentest::notifications_native ALIAS gentest_notifications_native)
    set_target_properties(gentest_notifications_native PROPERTIES EXPORT_NAME notifications_native POSITION_INDEPENDENT_CODE ON)
    target_link_libraries(gentest_notifications_native PUBLIC gentest::notifications Threads::Threads)
    target_sources(gentest_notifications_native PUBLIC FILE_SET public_headers TYPE HEADERS
        BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/notification_native.h)

    add_library(gentest_udp_relay STATIC
        ${PROJECT_SOURCE_DIR}/src/udp_lane.cpp
        ${PROJECT_SOURCE_DIR}/src/udp_relay.cpp)
    add_library(gentest::udp_relay ALIAS gentest_udp_relay)
    set_target_properties(gentest_udp_relay PROPERTIES EXPORT_NAME udp_relay POSITION_INDEPENDENT_CODE ON
        SPDX_LICENSE "${gentest_SPDX_LICENSE}")
    target_compile_features(gentest_udp_relay PUBLIC cxx_std_20)
    target_link_libraries(gentest_udp_relay PUBLIC Threads::Threads)
    if(WIN32)
        target_link_libraries(gentest_udp_relay PRIVATE ws2_32)
    endif()
    target_sources(gentest_udp_relay PUBLIC FILE_SET public_headers TYPE HEADERS
        BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/udp_relay.h)
endif()

# Linkage selection: default STATIC, optional SHARED
option(GENTEST_RUNTIME_SHARED "Build gentest_runtime as a shared library" OFF)
set(_gentest_runtime_libtype STATIC)
if(GENTEST_RUNTIME_SHARED)
    set(_gentest_runtime_libtype SHARED)
endif()

add_library(gentest_runtime ${_gentest_runtime_libtype}
    ${PROJECT_SOURCE_DIR}/src/async.cpp
    ${PROJECT_SOURCE_DIR}/src/bench_stats.cpp
    ${PROJECT_SOURCE_DIR}/src/bench_util.cpp
    ${PROJECT_SOURCE_DIR}/src/benchmark.cpp
    ${PROJECT_SOURCE_DIR}/src/context_api.cpp
    ${PROJECT_SOURCE_DIR}/src/death_watchdog.cpp
    ${PROJECT_SOURCE_DIR}/src/framework_events.cpp
    ${PROJECT_SOURCE_DIR}/src/recording.cpp
    ${PROJECT_SOURCE_DIR}/src/recording_report.cpp
    ${PROJECT_SOURCE_DIR}/src/log_sink.cpp
    ${PROJECT_SOURCE_DIR}/src/output_capture.cpp
    ${PROJECT_SOURCE_DIR}/src/runtime_context.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_async_executor.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_async_scheduler.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_async_state.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_case_invoker.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_async_status_renderer.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_case_result.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_cli.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_debug.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_fixture_runtime.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_measured_attachments.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_measured_executor.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_measured_format.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_measured_report.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_measured_report_output.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_orchestrator.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_output.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_replay.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_reporting.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_reporting_allure.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_selector.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_test_executor.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_test_plan.cpp
    ${PROJECT_SOURCE_DIR}/src/temporary_directory.cpp
    ${PROJECT_SOURCE_DIR}/src/runner_impl.cpp
    ${PROJECT_SOURCE_DIR}/src/team/member.cpp
    ${PROJECT_SOURCE_DIR}/src/team/supervisor.cpp
    ${PROJECT_SOURCE_DIR}/src/team/team.cpp
    ${PROJECT_SOURCE_DIR}/src/team/wire.cpp)
if(WIN32)
    target_sources(gentest_runtime PRIVATE ${PROJECT_SOURCE_DIR}/src/team/system_windows.cpp)
else()
    target_sources(gentest_runtime PRIVATE ${PROJECT_SOURCE_DIR}/src/team/system_posix.cpp)
endif()

# The fallback escape must remain opaque even in unity and IPO-enabled builds.
# Source options follow target options, overriding inherited /GL or -flto.
set_source_files_properties(${PROJECT_SOURCE_DIR}/src/bench_util.cpp PROPERTIES
    SKIP_UNITY_BUILD_INCLUSION ON
    COMPILE_OPTIONS "$<$<CXX_COMPILER_ID:MSVC>:/GL->;$<$<CXX_COMPILER_ID:GNU,Clang,AppleClang>:-fno-lto>")

add_library(gentest_main STATIC
    ${PROJECT_SOURCE_DIR}/src/gentest_main.cpp)

set_property(TARGET ${PROJECT_NAME} gentest_runtime gentest_main
    PROPERTY SPDX_LICENSE "${gentest_SPDX_LICENSE}")

# The runner prints this in --help; only the runtime reads it.
target_compile_definitions(gentest_runtime PRIVATE GENTEST_VERSION_STR="${PROJECT_VERSION}")

target_link_libraries(gentest_main
    PUBLIC
        ${PROJECT_NAME}
    PRIVATE
        gentest_runtime)

if(GENTEST_RUNTIME_SHARED)
    # ELF SONAME and Mach-O install name follow the runtime ABI major.
    set_target_properties(gentest_runtime PROPERTIES
        POSITION_INDEPENDENT_CODE ON
        VERSION "${PROJECT_VERSION}"
        SOVERSION "${PROJECT_VERSION_MAJOR}")
    if(WIN32)
        # PE imports name the DLL directly. Keep the import library's link name.
        set_target_properties(gentest_runtime PROPERTIES RUNTIME_OUTPUT_NAME "gentest_runtime-${PROJECT_VERSION_MAJOR}")
    endif()

    # Export only explicit runtime API symbols in shared builds.
    target_compile_definitions(gentest_runtime
        PUBLIC GENTEST_RUNTIME_SHARED
        PRIVATE GENTEST_RUNTIME_BUILDING)
    set_target_properties(gentest_runtime PROPERTIES
        CXX_VISIBILITY_PRESET hidden
        VISIBILITY_INLINES_HIDDEN ON)
endif()

# Some of a team's processes leave without exit handlers, so they have to write their counters themselves.
if("${CMAKE_CXX_FLAGS}" MATCHES "--coverage" AND NOT WIN32)
    target_compile_definitions(gentest_runtime PRIVATE GENTEST_COVERAGE)
endif()

target_link_libraries(gentest_runtime
    PUBLIC
        gentest::notifications
        ${GENTEST_FMT_LINK_TARGET})
if(WIN32)
    target_link_libraries(gentest_runtime PRIVATE advapi32 shell32)

    # The module BMI carries the producer's fmt configuration. Its importers
    # must see the same declarations when they include fmt headers.
    if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        target_compile_definitions(gentest_runtime INTERFACE FMT_USE_CONSTEVAL=0)
    endif()
endif()

target_include_directories(gentest_runtime
    PRIVATE
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/third_party/include>)
target_include_directories(gentest_runtime SYSTEM PRIVATE $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/third_party/cbor_tags/include>)

target_include_directories(${PROJECT_NAME}
    PUBLIC
        $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
        "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

target_compile_features(gentest_runtime PUBLIC cxx_std_20)
target_compile_features(${PROJECT_NAME} PUBLIC cxx_std_20)

# For LLVM 21+ with libc++, explicitly link LLVM's libc++ to avoid ABI issues
if(CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND APPLE)
    # Detect if we're using Homebrew LLVM (not Apple Clang)
    get_filename_component(_compiler_dir "${CMAKE_CXX_COMPILER}" DIRECTORY)
    get_filename_component(_llvm_prefix "${_compiler_dir}/.." ABSOLUTE)
    # Check if this is Homebrew LLVM by looking for the libc++ in the LLVM tree
    if(EXISTS "${_llvm_prefix}/lib/c++/libc++.dylib")
        # Build tree only: an installed package must not export this machine's
        # absolute Homebrew path in INTERFACE_LINK_LIBRARIES.
        target_link_libraries(gentest_runtime PUBLIC "$<BUILD_INTERFACE:${_llvm_prefix}/lib/c++/libc++.dylib>")
        message(STATUS "gentest_runtime: linking LLVM libc++: ${_llvm_prefix}/lib/c++/libc++.dylib")
    endif()
endif()

# Glob all header files
file(GLOB _gentest_headers
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/*.h
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/*.hpp
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/*.inl
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/detail/*.h
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/detail/*.hpp
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/detail/*.inl
)
# gentest::harness installs these where it is built.
list(REMOVE_ITEM _gentest_headers
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/harness.h
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/harness_client.h)

set(_gentest_module_interfaces
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/gentest.cppm
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/gentest.assertions.cppm
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/gentest.bench_util.cppm
    ${PROJECT_SOURCE_DIR}/include/${PROJECT_NAME}/gentest.mock.cppm)

target_link_libraries(${PROJECT_NAME}
    PUBLIC gentest_runtime)

# Publish headers for dependents (and install/export them via FILE_SET)
target_sources(gentest_runtime
    PUBLIC
        FILE_SET public_headers
            TYPE HEADERS
            BASE_DIRS ${PROJECT_SOURCE_DIR}/include
            FILES ${_gentest_headers}
)

if(GENTEST_PUBLIC_MODULES_ENABLED)
    # The gentest target is the single owner of the public named-module
    # surface. gentest_runtime and gentest_main re-export it transitively.
    target_sources(${PROJECT_NAME}
        PUBLIC
            FILE_SET cxx_modules
                TYPE CXX_MODULES
                BASE_DIRS ${PROJECT_SOURCE_DIR}/include
                FILES ${_gentest_module_interfaces}
    )
endif()

if(${PROJECT_NAME}_INSTALL AND GENTEST_PUBLIC_MODULES_ENABLED)
    install(FILES ${_gentest_module_interfaces}
        DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}/${PROJECT_NAME}"
        COMPONENT Development)
endif()

if(GENTEST_ENABLE_CPS)
    # CPS intentionally supports only configuration-dependent generator
    # expressions. Release archives are host/toolchain-specific, so resolve
    # the annotation warning flag while producing the package.
    if(CMAKE_CXX_COMPILER_ID MATCHES "^(Clang|AppleClang)$")
        target_compile_options(${PROJECT_NAME} PUBLIC -Wno-unknown-attributes -Wno-attributes)
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_compile_options(${PROJECT_NAME} PUBLIC -Wno-attributes)
    elseif(MSVC)
        target_compile_options(${PROJECT_NAME} PUBLIC /wd5030)
    endif()
else()
    target_compile_options(${PROJECT_NAME}
        PUBLIC
            $<$<COMPILE_LANG_AND_ID:CXX,Clang>:-Wno-unknown-attributes;-Wno-attributes>
            $<$<COMPILE_LANG_AND_ID:CXX,AppleClang>:-Wno-unknown-attributes;-Wno-attributes>
            $<$<COMPILE_LANG_AND_ID:CXX,GNU>:-Wno-attributes>
            $<$<COMPILE_LANG_AND_ID:CXX,MSVC>:/wd5030>)
endif()

if(NOT TARGET gentest::gentest)
    add_library(gentest::gentest ALIAS ${PROJECT_NAME})
endif()
if(NOT TARGET gentest::gentest_runtime)
    add_library(gentest::gentest_runtime ALIAS gentest_runtime)
endif()
if(NOT TARGET gentest::gentest_main)
    add_library(gentest::gentest_main ALIAS gentest_main)
endif()
