cmake_minimum_required(VERSION 3.31)
project(team_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(team_tests cases.hpp)
target_compile_features(team_tests PRIVATE cxx_std_20)
target_link_libraries(team_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(team_tests)
gentest_discover_tests(team_tests)
