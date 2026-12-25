cmake_minimum_required(VERSION 3.31)
project(gentest_module_cpp_source LANGUAGES CXX)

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

if(TEST_ENV_LAUNCHER)
    # Put the real launcher in both the Ninja rule and the exported compile command.
    string(REPLACE "<CMAKE_CXX_COMPILER>" "\"${CMAKE_COMMAND}\" -E env GENTEST_TEST_LAUNCHER=1 -- <CMAKE_CXX_COMPILER>"
        CMAKE_CXX_COMPILE_OBJECT "${CMAKE_CXX_COMPILE_OBJECT}")
endif()

add_executable(cpp_source_module_tests)

target_sources(cpp_source_module_tests
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/import_only.cpp
    PRIVATE
        FILE_SET cpp_source_cases TYPE CXX_MODULES FILES
            ${CMAKE_CURRENT_SOURCE_DIR}/cases.cpp
            ${CMAKE_CURRENT_SOURCE_DIR}/imported_cases.cpp)
# Clang accepts a precompiled header ahead of a module unit, but not its text.
if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "GNU")
    target_precompile_headers(cpp_source_module_tests PRIVATE <vector>)
endif()

set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/cases.cpp PROPERTIES
    CXX_SCAN_FOR_MODULES ON
    GENTEST_MODULE_NAME gentest.cpp_source_cases)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/import_only.cpp PROPERTIES
    CXX_SCAN_FOR_MODULES ON)
set_source_files_properties(${CMAKE_CURRENT_SOURCE_DIR}/imported_cases.cpp PROPERTIES
    CXX_SCAN_FOR_MODULES ON
    GENTEST_MODULE_NAME gentest.cpp_source_imported_cases)

target_link_libraries(cpp_source_module_tests PRIVATE gentest::gentest gentest::gentest_main)
target_compile_features(cpp_source_module_tests PRIVATE cxx_std_20)

gentest_attach_codegen(cpp_source_module_tests
    MODULE_REGISTRATION
    FILE_SET cpp_source_cases
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")

# Keep the source-built host-tool path distinct from external-tool consumers,
# including when a compiler cache reuses the tool's object files.
if(NOT DEFINED GENTEST_CODEGEN_EXECUTABLE OR "${GENTEST_CODEGEN_EXECUTABLE}" STREQUAL "")
    if(NOT TARGET gentest_codegen)
        message(FATAL_ERROR "In-tree codegen fixture did not create gentest_codegen")
    endif()
    get_target_property(_codegen_imported gentest_codegen IMPORTED)
    if(_codegen_imported)
        message(FATAL_ERROR "In-tree codegen fixture unexpectedly imported its host tool")
    endif()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/native_codegen_path.txt" CONTENT "$<TARGET_FILE:gentest_codegen>")
endif()

get_target_property(_module_registration_sources cpp_source_module_tests SOURCES)
set(_generated_registration_count 0)
foreach(_source IN LISTS _module_registration_sources)
    if(_source MATCHES "\\.gentest\\.cpp$")
        math(EXPR _generated_registration_count "${_generated_registration_count} + 1")
        get_source_file_property(_skip_linting "${_source}"
            TARGET_DIRECTORY cpp_source_module_tests SKIP_LINTING)
        if(NOT _skip_linting)
            message(FATAL_ERROR "Generated module registration does not set SKIP_LINTING: ${_source}")
        endif()
    endif()
endforeach()
if(_generated_registration_count EQUAL 0)
    message(FATAL_ERROR "Expected module registration sources on the target")
endif()
