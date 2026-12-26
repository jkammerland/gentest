cmake_minimum_required(VERSION 3.31)
project(gentest_codegen_target_inputs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(gentest_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(GENTEST_BUILD_CODEGEN OFF CACHE BOOL "" FORCE)
add_subdirectory("${GENTEST_SOURCE_DIR}" gentest EXCLUDE_FROM_ALL)

# Only the declared producers must precede discovery.
add_executable(ordered ordered.cpp ordered.hpp)
foreach(name IN ITEMS direct forwarded)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/${name}")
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
target_link_libraries(ordered PRIVATE gentest::gentest_main fixture::direct forwarding)
gentest_attach_codegen(ordered DEPENDS direct_producer forwarded_producer)

# Inferring ordering from links would create a cycle through the archive.
add_library(reader OBJECT empty.cpp)
get_target_property(ordered_codegen ordered GENTEST_CODEGEN_DEP_TARGET)
add_dependencies(reader ${ordered_codegen})
add_library(packed STATIC $<TARGET_OBJECTS:reader>)
target_link_libraries(ordered PRIVATE packed)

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

# A comma is part of the path and separates nothing.
file(COPY defs.hpp DESTINATION "${CMAKE_CURRENT_BINARY_DIR}/a,b")
gentest_add_mocks(comma_mocks
    DEFS "${CMAKE_CURRENT_BINARY_DIR}/a,b/defs.hpp"
    BASE_DIRS "${CMAKE_CURRENT_BINARY_DIR}/a,b"
    HEADER_NAME comma_mocks.hpp)

# Each call has one word that no option absorbs.
add_executable(typo empty.cpp)
gentest_attach_codegen(typo STRICT_FIXTURES)
gentest_discover_tests(late_tests FAIL_IF_EMPTY)
gentest_add_mocks(my--mocks HEADERS DEFS early.hpp)

get_target_property(mock_sources my--mocks SOURCES)
file(WRITE "${CMAKE_BINARY_DIR}/paths.cmake" "set(MOCK_SOURCES [[${mock_sources}]])\n")
foreach(target IN ITEMS ordered unit_tests comma_mocks)
    get_target_property(codegen ${target} GENTEST_CODEGEN_DEP_TARGET)
    get_target_property(outputs ${target} GENTEST_CODEGEN_OUTPUTS)
    file(APPEND "${CMAKE_BINARY_DIR}/paths.cmake"
        "set(${target}_CODEGEN ${codegen})\n"
        "set(${target}_OUTPUTS [[${outputs}]])\n")
endforeach()
