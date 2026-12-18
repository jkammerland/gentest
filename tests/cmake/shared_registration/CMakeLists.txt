cmake_minimum_required(VERSION 4.5)
project(shared_registration LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_CXX_MODULE_STD OFF)
if(NOT SIBLING_IMPORTS)
    find_package(gentest CONFIG REQUIRED)
endif()

# Keep the interface names identical across consumers to exercise target isolation.
foreach(suite IN ITEMS first second)
    set(source "${CMAKE_CURRENT_BINARY_DIR}/src/${suite}")
    foreach(file IN ITEMS CMakeLists.txt cases.cppm fallback.cppm main.cpp)
        configure_file("suite/${file}" "${source}/${file}" COPYONLY)
    endforeach()
    add_subdirectory("${source}" "${suite}")
endforeach()
