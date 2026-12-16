cmake_minimum_required(VERSION 3.31)
project(gentest_declaration_headers LANGUAGES CXX)

include(CTest)
set(CMAKE_CXX_EXTENSIONS OFF)
option(DECLARATION_HEADERS_PCH "Precompile the common assertion header for test bodies" OFF)

find_package(gentest CONFIG REQUIRED)

# Keep the optional PCH private to the authored test bodies.
add_library(test_bodies OBJECT parse.cpp print.cpp)
target_compile_features(test_bodies PRIVATE cxx_std_20)
set_property(TARGET test_bodies PROPERTY CXX_SCAN_FOR_MODULES OFF)
target_link_libraries(test_bodies PRIVATE gentest::gentest)
if(DECLARATION_HEADERS_PCH)
    target_precompile_headers(test_bodies PRIVATE <gentest/assertions.h>)
endif()

# Scan declarations and compile the generated registrations on the executable.
add_executable(decimal_tests)
target_compile_features(decimal_tests PRIVATE cxx_std_20)
target_link_libraries(decimal_tests PRIVATE test_bodies gentest::gentest_main)
gentest_attach_codegen(decimal_tests SOURCES parse.hpp print.hpp)
gentest_discover_tests(decimal_tests)
