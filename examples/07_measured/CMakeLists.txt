cmake_minimum_required(VERSION 3.31)
project(measured_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

add_executable(measured_tests cases.hpp)
target_compile_features(measured_tests PRIVATE cxx_std_20)
target_link_libraries(measured_tests PRIVATE gentest::gentest_main)

gentest_attach_codegen(measured_tests)
# CTest uses short smoke settings; run the executable directly for measurements.
gentest_discover_tests(measured_tests EXTRA_ARGS
    --bench-epochs=3 --bench-warmup=1
    --bench-min-epoch-time-s=0.0001 --bench-min-total-time-s=0
    --bench-max-total-time-s=0.02)
