cmake_minimum_required(VERSION 3.31)
project(gentest_process_supervision LANGUAGES CXX)

find_package(gentest CONFIG REQUIRED)
find_package(Python3 REQUIRED COMPONENTS Interpreter)
find_program(_supervisor NAMES gentest_supervise REQUIRED)

enable_testing()
add_test(NAME supervise_http_server
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_CURRENT_SOURCE_DIR}/supervise_http.py" "${_supervisor}")
set_tests_properties(supervise_http_server PROPERTIES TIMEOUT 40)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
add_executable(service_tests cases.hpp)
target_compile_features(service_tests PRIVATE cxx_std_20)
target_link_libraries(service_tests PRIVATE gentest::gentest_main)
gentest_attach_codegen(service_tests)

# Setup, clients and cleanup run in separate processes. The clients share
# one request slot, so they also need mutual exclusion under ctest -j.
gentest_discover_tests(service_tests TEST_FILTER "service/start" FAIL_ON_EMPTY
    PROPERTIES FIXTURES_SETUP worker TIMEOUT 20)
gentest_discover_tests(service_tests TEST_FILTER "service/client/*" FAIL_ON_EMPTY
    PROPERTIES FIXTURES_REQUIRED worker RESOURCE_LOCK mailbox TIMEOUT 15)
gentest_discover_tests(service_tests TEST_FILTER "service/stop" FAIL_ON_EMPTY
    PROPERTIES FIXTURES_CLEANUP worker TIMEOUT 15)
