cmake_minimum_required(VERSION 3.31)
project(hello_modules_example LANGUAGES CXX)

include(CTest)

# Match the C++ dialect of the imported modules.
set(CMAKE_CXX_EXTENSIONS OFF)

find_package(gentest CONFIG REQUIRED)

get_target_property(module_sets gentest::gentest INTERFACE_CXX_MODULE_SETS)
if(NOT module_sets)
    message(FATAL_ERROR "This example needs gentest installed with -DGENTEST_ENABLE_PUBLIC_MODULES=ON")
endif()

add_executable(hello_modules_tests)
target_compile_features(hello_modules_tests PRIVATE cxx_std_20)
target_sources(hello_modules_tests PRIVATE
    FILE_SET module_cases TYPE CXX_MODULES FILES cases.cppm)
target_link_libraries(hello_modules_tests PRIVATE gentest::gentest gentest::gentest_main)

gentest_attach_codegen(hello_modules_tests
    MODULE_REGISTRATION
    FILE_SET module_cases)
gentest_discover_tests(hello_modules_tests)
