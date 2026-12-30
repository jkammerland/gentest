cmake_minimum_required(VERSION 3.31)
project(fixtures_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(fixtures_tests cases.hpp)
target_compile_features(fixtures_tests PRIVATE cxx_std_20)
target_link_libraries(fixtures_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(fixtures_tests)
gentest_discover_tests(fixtures_tests)
