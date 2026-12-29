cmake_minimum_required(VERSION 3.31)
project(hello_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(hello_tests cases.hpp)
target_compile_features(hello_tests PRIVATE cxx_std_20)
target_link_libraries(hello_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(hello_tests)
gentest_discover_tests(hello_tests)
