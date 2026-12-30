cmake_minimum_required(VERSION 3.31)
project(gentest_team_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(gentest_team cases.hpp)
target_compile_features(gentest_team PRIVATE cxx_std_20)
target_link_libraries(gentest_team PRIVATE gentest::gentest_main)

gentest_attach_codegen(gentest_team)
gentest_discover_tests(gentest_team)
