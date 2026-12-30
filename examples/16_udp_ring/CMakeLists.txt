cmake_minimum_required(VERSION 3.31)
project(udp_ring_example LANGUAGES CXX)

include(CTest)
if(NOT TARGET gentest::gentest_main)
    find_package(gentest CONFIG REQUIRED)
endif()
find_package(Boost 1.85 CONFIG REQUIRED)

add_executable(asio_ring_peer peer.cpp)
target_link_libraries(asio_ring_peer PRIVATE gentest::harness_client Boost::headers)
target_compile_definitions(asio_ring_peer PRIVATE BOOST_ASIO_NO_DEPRECATED)

add_executable(udp_ring_tests cases.cpp)
target_link_libraries(udp_ring_tests PRIVATE gentest::gentest_main gentest::harness)
target_compile_definitions(udp_ring_tests PRIVATE RING_PEER="$<TARGET_FILE:asio_ring_peer>")
add_dependencies(udp_ring_tests asio_ring_peer)

gentest_attach_codegen(udp_ring_tests)
gentest_discover_tests(udp_ring_tests FAIL_ON_EMPTY PROPERTIES TIMEOUT 90 LABELS harness)
