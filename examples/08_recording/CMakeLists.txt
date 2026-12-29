cmake_minimum_required(VERSION 3.31)
project(recording_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(recording_tests cases.hpp)
target_compile_features(recording_tests PRIVATE cxx_std_20)
target_link_libraries(recording_tests PRIVATE gentest::gentest_main)

option(RECORDING_WITH_GLAZE "Record JSON snapshots with Glaze (C++23)" OFF)
if(RECORDING_WITH_GLAZE)
    find_package(glaze 9.1.0 CONFIG REQUIRED)
    target_link_libraries(recording_tests PRIVATE glaze::glaze)
    target_compile_definitions(recording_tests PRIVATE RECORDING_WITH_GLAZE=1)
endif()

option(RECORDING_WITH_CBOR "Record CBOR snapshots with cbor_tags (C++20)" OFF)
if(RECORDING_WITH_CBOR)
    find_package(cbor_tags 0.29.0 CONFIG REQUIRED)
    target_link_libraries(recording_tests PRIVATE cbor::tags)
    target_compile_definitions(recording_tests PRIVATE RECORDING_WITH_CBOR=1)
endif()

gentest_attach_codegen(recording_tests)
# CTest uses short smoke settings; run the executable directly for measurements.
gentest_discover_tests(recording_tests EXTRA_ARGS
    --bench-epochs=3 --bench-warmup=1
    --bench-min-epoch-time-s=0.0001 --bench-min-total-time-s=0
    --bench-max-total-time-s=0.02)
