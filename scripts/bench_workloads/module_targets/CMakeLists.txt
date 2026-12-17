cmake_minimum_required(VERSION 4.5)
project(module_targets LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_SCAN_FOR_MODULES ON)
find_package(gentest CONFIG REQUIRED)

if(LAYOUT STREQUAL "registration")
    add_library(registration STATIC)
    target_sources(registration PUBLIC FILE_SET CXX_MODULES FILES registration.cppm)
    target_link_libraries(registration PRIVATE gentest::gentest_runtime)
endif()

foreach(index RANGE 1 ${SUITES})
    add_subdirectory(suite_${index})
endforeach()

file(WRITE "${CMAKE_BINARY_DIR}/settings.txt"
    "compiler=${CMAKE_CXX_COMPILER} ${CMAKE_CXX_COMPILER_VERSION}\n"
    "flags=${CMAKE_CXX_FLAGS} ${CMAKE_CXX_FLAGS_RELEASE}\n"
    "cmake=${CMAKE_VERSION}\n"
    "gentest=${gentest_VERSION}\n")
