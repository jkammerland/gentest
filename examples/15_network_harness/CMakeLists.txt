cmake_minimum_required(VERSION 3.31)
project(network_harness_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(udp_peer peer.cpp)
target_link_libraries(udp_peer PRIVATE gentest::harness_client)

add_executable(network_harness_tests cases.hpp)
target_compile_features(network_harness_tests PRIVATE cxx_std_20)
target_link_libraries(network_harness_tests PRIVATE gentest::gentest_main gentest::harness)
target_compile_definitions(network_harness_tests PRIVATE PEER="$<TARGET_FILE:udp_peer>")
add_dependencies(network_harness_tests udp_peer)

gentest_attach_codegen(network_harness_tests)
gentest_discover_tests(network_harness_tests FAIL_ON_EMPTY PROPERTIES TIMEOUT 60 LABELS harness)
