cmake_minimum_required(VERSION 3.31)
project(udp_relay_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED COMPONENTS UdpNetwork)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

add_executable(udp_relay_tests cases.hpp)
target_compile_features(udp_relay_tests PRIVATE cxx_std_20)
target_link_libraries(udp_relay_tests PRIVATE gentest::gentest_main gentest::process gentest::udp_relay)
target_compile_definitions(udp_relay_tests PRIVATE
    PYTHON="${Python3_EXECUTABLE}"
    PROGRAMS="${CMAKE_CURRENT_SOURCE_DIR}")

gentest_attach_codegen(udp_relay_tests)
gentest_discover_tests(udp_relay_tests)
