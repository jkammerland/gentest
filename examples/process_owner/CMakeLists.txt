cmake_minimum_required(VERSION 3.31)
project(gentest_process_owner LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(gentest_process_owner cases.cpp)
target_compile_features(gentest_process_owner PRIVATE cxx_std_20)
target_link_libraries(gentest_process_owner PRIVATE gentest::gentest_main gentest::process)
target_compile_definitions(gentest_process_owner PRIVATE PROCESS_PYTHON="${Python3_EXECUTABLE}")

gentest_attach_codegen(gentest_process_owner)
gentest_discover_tests(gentest_process_owner)
