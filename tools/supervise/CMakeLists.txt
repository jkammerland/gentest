if(WIN32)
    set(_gentest_process_source process_windows.cpp)
else()
    set(_gentest_process_source process_posix.cpp)
endif()

add_executable(gentest_supervise main.cpp ${_gentest_process_source} ../../src/death_watchdog.cpp)
target_compile_features(gentest_supervise PRIVATE cxx_std_20)
target_include_directories(gentest_supervise PRIVATE ../../src)
target_link_libraries(gentest_supervise PRIVATE gentest::notifications)
if(WIN32)
    target_link_libraries(gentest_supervise PRIVATE shell32)
endif()

# Keep both host executables together so a cross build can find the supervisor beside codegen.
if(NOT CMAKE_RUNTIME_OUTPUT_DIRECTORY)
    get_filename_component(_gentest_tools_dir "${CMAKE_CURRENT_BINARY_DIR}" DIRECTORY)
    set_property(TARGET gentest_supervise PROPERTY RUNTIME_OUTPUT_DIRECTORY "${_gentest_tools_dir}")
endif()
set_property(TARGET gentest_supervise PROPERTY SPDX_LICENSE "${gentest_SPDX_LICENSE}")
if(NOT gentest_INSTALL AND NOT gentest_BUILD_TESTING)
    set_property(TARGET gentest_supervise PROPERTY EXCLUDE_FROM_ALL TRUE)
endif()

# Keep standalone process ownership independent of the test runner.
add_library(gentest_process STATIC process.cpp ${_gentest_process_source})
add_library(gentest::process ALIAS gentest_process)
set_target_properties(gentest_process PROPERTIES EXPORT_NAME process POSITION_INDEPENDENT_CODE ON
    SPDX_LICENSE "${gentest_SPDX_LICENSE}")
target_compile_features(gentest_process PUBLIC cxx_std_20)
target_link_libraries(gentest_process PUBLIC Threads::Threads)
target_sources(gentest_process PUBLIC FILE_SET public_headers TYPE HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/process.h)
