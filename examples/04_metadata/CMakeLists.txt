cmake_minimum_required(VERSION 3.31)
project(metadata_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(metadata_tests cases.hpp)
target_compile_features(metadata_tests PRIVATE cxx_std_20)
target_link_libraries(metadata_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(metadata_tests)
gentest_discover_tests(metadata_tests)
