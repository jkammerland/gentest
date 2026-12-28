cmake_minimum_required(VERSION 3.31)
project(gentest_network_harness_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(udp_peer peer.cpp)
target_link_libraries(udp_peer PRIVATE gentest::harness_client)

add_executable(gentest_network_harness cases.hpp)
target_compile_features(gentest_network_harness PRIVATE cxx_std_20)
target_link_libraries(gentest_network_harness PRIVATE gentest::gentest_main gentest::harness)
target_compile_definitions(gentest_network_harness PRIVATE PEER="$<TARGET_FILE:udp_peer>")
add_dependencies(gentest_network_harness udp_peer)

gentest_attach_codegen(gentest_network_harness)
gentest_discover_tests(gentest_network_harness PROPERTIES TIMEOUT 60)
