cmake_minimum_required(VERSION 3.31)
project(gentest_codegen_target_inputs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
include("${GENTEST_SOURCE_DIR}/cmake/GentestCodegen.cmake")

# Attached before its libraries are linked. Each library generates a header that
# ordered.hpp includes: one linked through an alias, one through an interface library.
add_executable(ordered ordered.cpp ordered.hpp)
gentest_attach_codegen(ordered)
foreach(name IN ITEMS direct forwarded)
    add_custom_command(
        OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/${name}/${name}.hpp"
        COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_SOURCE_DIR}/generated.hpp.in" "${CMAKE_CURRENT_BINARY_DIR}/${name}/${name}.hpp"
        VERBATIM)
    add_library(${name}_producer STATIC empty.cpp "${CMAKE_CURRENT_BINARY_DIR}/${name}/${name}.hpp")
    target_include_directories(${name}_producer PUBLIC "${CMAKE_CURRENT_BINARY_DIR}/${name}")
endforeach()
add_library(fixture::direct ALIAS direct_producer)
add_library(forwarding INTERFACE)
target_link_libraries(forwarding INTERFACE forwarded_producer)
target_link_libraries(ordered PRIVATE fixture::direct forwarding)

# CMake accepts static libraries that link each other.
add_library(cyclic STATIC empty.cpp ordered.hpp)
add_library(cyclic_helper STATIC empty.cpp)
target_link_libraries(cyclic PRIVATE cyclic_helper direct_producer)
target_link_libraries(cyclic_helper PRIVATE cyclic)
gentest_attach_codegen(cyclic SOURCES empty.cpp LINKED_WHOLE_ARCHIVE)

# The target belongs to unit/, and suite.hpp exists in both directories.
add_subdirectory(unit)
gentest_attach_codegen(unit_tests)

# late/ adds files after these calls. An explicit SOURCES list leaves them out on purpose.
add_executable(late_tests empty.cpp early.hpp)
gentest_attach_codegen(late_tests)
add_executable(narrowed_tests empty.cpp early.hpp)
gentest_attach_codegen(narrowed_tests SOURCES early.hpp)
add_subdirectory(late)

add_library(archived_tests STATIC empty.cpp early.hpp)
gentest_attach_codegen(archived_tests)

# Each call has one word that no option absorbs.
add_library(gentest::gentest INTERFACE IMPORTED)
gentest_attach_codegen(cyclic_helper STRICT_FIXTURES LINKED_WHOLE_ARCHIVE)
gentest_discover_tests(late_tests FAIL_IF_EMPTY)
gentest_add_mocks(my--mocks HEADERS DEFS early.hpp)

get_target_property(ordered_codegen ordered GENTEST_CODEGEN_DEP_TARGET)
get_target_property(unit_codegen unit_tests GENTEST_CODEGEN_DEP_TARGET)
get_target_property(ordered_outputs ordered GENTEST_CODEGEN_OUTPUTS)
get_target_property(unit_outputs unit_tests GENTEST_CODEGEN_OUTPUTS)
get_target_property(mock_sources my--mocks SOURCES)
file(WRITE "${CMAKE_BINARY_DIR}/paths.cmake"
    "set(ORDERED_CODEGEN ${ordered_codegen})\n"
    "set(UNIT_CODEGEN ${unit_codegen})\n"
    "set(ORDERED_OUTPUTS [[${ordered_outputs}]])\n"
    "set(UNIT_OUTPUTS [[${unit_outputs}]])\n"
    "set(MOCK_SOURCES [[${mock_sources}]])\n")
