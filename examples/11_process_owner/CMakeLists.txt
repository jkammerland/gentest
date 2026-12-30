cmake_minimum_required(VERSION 3.31)
project(process_owner_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(process_owner_tests cases.cpp)
target_compile_features(process_owner_tests PRIVATE cxx_std_20)
target_link_libraries(process_owner_tests PRIVATE gentest::gentest_main gentest::process)
target_compile_definitions(process_owner_tests PRIVATE PROCESS_PYTHON="${Python3_EXECUTABLE}")

gentest_attach_codegen(process_owner_tests)
gentest_discover_tests(process_owner_tests)
