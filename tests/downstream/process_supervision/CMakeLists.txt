cmake_minimum_required(VERSION 3.31)
project(gentest_process_supervision LANGUAGES CXX)

find_package(gentest CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(_supervisor NAMES gentest_supervise REQUIRED)

enable_testing()
add_test(NAME supervise_http_server
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/supervise_http.py" "${_supervisor}")
set_tests_properties(supervise_http_server PROPERTIES TIMEOUT 40)
