cmake_minimum_required(VERSION 3.31)
project(gentest_tu_collision_fixture LANGUAGES CXX)

# Export only the sources under test, including when CMake adds support targets
# for the selected compiler.
set(CMAKE_EXPORT_COMPILE_COMMANDS OFF)
add_library(tu_collision_objects OBJECT
    "${FIRST_SOURCE}"
    "${SECOND_SOURCE}")
target_compile_features(tu_collision_objects PRIVATE cxx_std_20)
set_property(TARGET tu_collision_objects PROPERTY EXPORT_COMPILE_COMMANDS ON)
