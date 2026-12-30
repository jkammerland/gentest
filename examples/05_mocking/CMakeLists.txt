cmake_minimum_required(VERSION 3.31)
project(mocking_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

gentest_add_mocks(payment_mocks
    DEFS payment_mocks.hpp
    HEADER_NAME public/payment_mocks.hpp)

add_executable(mocking_tests cases.hpp)
target_compile_features(mocking_tests PRIVATE cxx_std_20)
target_link_libraries(mocking_tests PRIVATE gentest::gentest_main)
gentest_link_mocks(mocking_tests PRIVATE payment_mocks)

gentest_attach_codegen(mocking_tests)
gentest_discover_tests(mocking_tests)
