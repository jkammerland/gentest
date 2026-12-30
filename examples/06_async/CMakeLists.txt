cmake_minimum_required(VERSION 3.31)
project(async_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(async_tests cases.cpp)
target_compile_features(async_tests PRIVATE cxx_std_20)
target_link_libraries(async_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(async_tests)
gentest_discover_tests(async_tests)
