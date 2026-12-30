cmake_minimum_required(VERSION 3.31)
project(declaration_headers_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

# Keep the optional precompiled header private to the test bodies.
option(DECLARATION_HEADERS_PCH "Precompile the common assertion header for test bodies" OFF)
add_library(test_bodies OBJECT parse.cpp print.cpp)
target_compile_features(test_bodies PRIVATE cxx_std_20)
set_target_properties(test_bodies PROPERTIES CXX_SCAN_FOR_MODULES OFF)
target_link_libraries(test_bodies PRIVATE gentest::gentest)
if(DECLARATION_HEADERS_PCH)
    target_precompile_headers(test_bodies PRIVATE <gentest/assertions.h>)
endif()

# Scan the declarations and compile the generated registrations on the executable.
add_executable(declaration_headers_tests)
target_compile_features(declaration_headers_tests PRIVATE cxx_std_20)
target_link_libraries(declaration_headers_tests PRIVATE test_bodies gentest::gentest_main)

gentest_attach_codegen(declaration_headers_tests SOURCES parse.hpp print.hpp)
gentest_discover_tests(declaration_headers_tests)
