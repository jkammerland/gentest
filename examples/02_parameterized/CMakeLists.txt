cmake_minimum_required(VERSION 3.31)
project(parameterized_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(parameterized_tests cases.hpp)
target_compile_features(parameterized_tests PRIVATE cxx_std_20)
target_link_libraries(parameterized_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(parameterized_tests)
gentest_discover_tests(parameterized_tests)
