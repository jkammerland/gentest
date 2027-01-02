cmake_minimum_required(VERSION 3.31)
project(gentest_examples LANGUAGES C CXX)

include(CTest)
include(FetchContent)

# Use an installed gentest that is new enough, or else build the one in this checkout.
option(GENTEST_BUILD_CODEGEN "Build the code generator of this checkout" ON)
set(GENTEST_ENABLE_PUBLIC_MODULES AUTO CACHE STRING "Build the C++ modules of this checkout (AUTO, ON or OFF)")
# Example 14 needs the multi-peer API on systems that build the UDP relay.
if(WIN32 OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Darwin)$")
    set(udp_component COMPONENTS UdpNetwork)
endif()
FetchContent_Declare(gentest
    SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/.."
    EXCLUDE_FROM_ALL
    FIND_PACKAGE_ARGS 2.9 CONFIG ${udp_component})
FetchContent_MakeAvailable(gentest)
if(gentest_FOUND)
    message(STATUS "Using the installed gentest ${gentest_VERSION} in ${gentest_DIR}")
else()
    message(STATUS "Using the gentest in this checkout")
endif()

find_package(Python3 COMPONENTS Interpreter)
find_package(Boost 1.85 CONFIG QUIET)

# Add an example if the targets it needs exist here.
function(add_example directory)
    foreach(target IN LISTS ARGN)
        if(NOT TARGET ${target})
            message(STATUS "Skipping ${directory}: ${target} is not available")
            return()
        endif()
    endforeach()
    add_subdirectory(${directory})
endfunction()

add_example(00_hello)
add_example(01_hello_source_file)
add_example(02_parameterized)
add_example(03_fixtures)
add_example(04_metadata)
add_example(05_mocking)
add_example(06_async)
add_example(07_measured)
add_example(08_recording)
add_example(09_declaration_headers)

get_target_property(gentest_modules gentest::gentest INTERFACE_CXX_MODULE_SETS)
if(gentest_modules)
    add_example(10_hello_modules)
else()
    message(STATUS "Skipping 10_hello_modules: this gentest has no C++ modules")
endif()

add_example(11_process_owner gentest::process Python3::Interpreter)
add_example(12_team)
add_example(13_notifications gentest::notifications_native)
add_example(14_udp_relay gentest::process gentest::udp_relay Python3::Interpreter)
add_example(15_network_harness gentest::harness)
add_example(16_udp_ring gentest::harness Boost::headers)
