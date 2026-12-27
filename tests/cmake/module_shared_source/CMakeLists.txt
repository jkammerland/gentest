cmake_minimum_required(VERSION 3.31)
project(module_shared_source LANGUAGES CXX)

set(CMAKE_CXX_EXTENSIONS OFF)
set(gentest_BUILD_TESTING OFF CACHE BOOL "")
include("${GENTEST_SOURCE_DIR}/tests/cmake/GentestFixtureDependency.cmake")
gentest_fixture_add_gentest(gentest)

foreach(target IN ITEMS plain checked)
    add_executable(${target})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_link_libraries(${target} PRIVATE gentest::gentest_main)
    target_sources(${target} PRIVATE
        FILE_SET cases TYPE CXX_MODULES FILES cases.cppm
        FILE_SET parts TYPE CXX_MODULES FILES part.cppm)
    if(target STREQUAL "checked")
        # Only this target needs the dependency scan to find the support module.
        target_compile_definitions(checked PRIVATE MODE=2 WITH_CHECKS=1)
        target_sources(checked PRIVATE FILE_SET cases TYPE CXX_MODULES FILES support.cppm)
    else()
        target_compile_definitions(plain PRIVATE MODE=1)
    endif()

    gentest_attach_codegen(${target} MODULE_REGISTRATION FILE_SET cases)
endforeach()
