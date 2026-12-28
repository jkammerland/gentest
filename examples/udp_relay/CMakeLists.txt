cmake_minimum_required(VERSION 3.31)
project(gentest_udp_relay_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(gentest_udp_relay cases.hpp)
target_compile_features(gentest_udp_relay PRIVATE cxx_std_20)
target_link_libraries(gentest_udp_relay PRIVATE gentest::gentest_main gentest::process gentest::udp_relay)
target_compile_definitions(gentest_udp_relay PRIVATE
    PYTHON="${Python3_EXECUTABLE}"
    PROGRAMS="${CMAKE_CURRENT_SOURCE_DIR}")

gentest_attach_codegen(gentest_udp_relay)
gentest_discover_tests(gentest_udp_relay)
