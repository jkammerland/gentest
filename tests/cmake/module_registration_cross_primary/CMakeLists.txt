cmake_minimum_required(VERSION 3.31)
project(gentest_module_registration_cross_primary LANGUAGES CXX)

if(NOT DEFINED GENTEST_SOURCE_DIR OR "${GENTEST_SOURCE_DIR}" STREQUAL "")
    message(FATAL_ERROR "GENTEST_SOURCE_DIR must point at the gentest source tree")
endif()

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(gentest_BUILD_TESTING OFF CACHE BOOL "" FORCE)
if(DEFINED GENTEST_CODEGEN_EXECUTABLE AND NOT "${GENTEST_CODEGEN_EXECUTABLE}" STREQUAL "")
    set(GENTEST_BUILD_CODEGEN OFF CACHE BOOL "" FORCE)
else()
    set(GENTEST_BUILD_CODEGEN ON CACHE BOOL "" FORCE)
endif()

include("${GENTEST_SOURCE_DIR}/tests/cmake/GentestFixtureDependency.cmake")
gentest_fixture_add_gentest(gentest)

add_executable(module_registration_cross_primary_tests cases_impl.cpp)
target_sources(module_registration_cross_primary_tests
    PRIVATE
        FILE_SET module_cases TYPE CXX_MODULES FILES
            provider.cppm
            consumer.cppm)
target_link_libraries(module_registration_cross_primary_tests PRIVATE gentest::gentest gentest::gentest_main)
target_compile_features(module_registration_cross_primary_tests PRIVATE cxx_std_20)
if(STORY116_NON_REEXPORT)
    target_compile_definitions(module_registration_cross_primary_tests PRIVATE STORY116_NON_REEXPORT=1)
endif()

gentest_attach_codegen(module_registration_cross_primary_tests
    MODULE_REGISTRATION
    FILE_SET module_cases
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
