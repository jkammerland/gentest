cmake_minimum_required(VERSION 3.31)
project(gentest_codegen_target_inputs LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
set(gentest_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(GENTEST_BUILD_CODEGEN OFF CACHE BOOL "" FORCE)
add_subdirectory("${GENTEST_SOURCE_DIR}" gentest EXCLUDE_FROM_ALL)

# Attached before its libraries are linked. Each library generates a header that
# ordered.hpp includes: one linked through an alias, one through an interface
# library, and one that an imported library waits for. package/ uses the last one.
add_executable(ordered ordered.cpp ordered.hpp)
gentest_attach_codegen(ordered)
foreach(name IN ITEMS direct forwarded imported wrapped)
    # CMake checks that the include directories of imported libraries exist.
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
add_library(fixture::imported INTERFACE IMPORTED)
target_include_directories(fixture::imported INTERFACE "${CMAKE_CURRENT_BINARY_DIR}/imported")
add_dependencies(fixture::imported imported_producer)
target_link_libraries(ordered PRIVATE gentest::gentest_main fixture::direct forwarding fixture::imported)

# CMake accepts static libraries that link each other.
add_library(cyclic STATIC empty.cpp ordered.hpp)
add_library(cyclic_helper STATIC empty.cpp)
add_library(cyclic_wrapped STATIC empty.cpp)
add_library(cyclic_optimized STATIC empty.cpp)
target_link_libraries(cyclic PRIVATE cyclic_helper cyclic_wrapped cyclic_optimized direct_producer)
target_link_libraries(cyclic_helper PRIVATE cyclic)
target_link_libraries(cyclic_wrapped PRIVATE "$<BUILD_INTERFACE:cyclic>")
target_link_libraries(cyclic_optimized PRIVATE optimized cyclic)
gentest_attach_codegen(cyclic SOURCES empty.cpp LINKED_WHOLE_ARCHIVE)

# A linked library may itself wait for the generated files.
add_library(reader OBJECT empty.cpp)
target_link_libraries(ordered PRIVATE reader)
get_target_property(ordered_codegen ordered GENTEST_CODEGEN_DEP_TARGET)
add_dependencies(reader ${ordered_codegen})

# The target belongs to unit/, and suite.hpp exists in both directories.
add_subdirectory(unit)
gentest_attach_codegen(unit_tests)

# Only this directory sees the library that find_package() imports there.
add_subdirectory(package)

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
gentest_attach_codegen(cyclic_helper STRICT_FIXTURES LINKED_WHOLE_ARCHIVE)
gentest_discover_tests(late_tests FAIL_IF_EMPTY)
gentest_add_mocks(my--mocks HEADERS DEFS early.hpp)

get_target_property(mock_sources my--mocks SOURCES)
file(WRITE "${CMAKE_BINARY_DIR}/paths.cmake" "set(MOCK_SOURCES [[${mock_sources}]])\n")
foreach(target IN ITEMS ordered cyclic unit_tests package_tests package_mocks comma_mocks)
    get_target_property(codegen ${target} GENTEST_CODEGEN_DEP_TARGET)
    get_target_property(outputs ${target} GENTEST_CODEGEN_OUTPUTS)
    file(APPEND "${CMAKE_BINARY_DIR}/paths.cmake"
        "set(${target}_CODEGEN ${codegen})\n"
        "set(${target}_OUTPUTS [[${outputs}]])\n")
endforeach()
