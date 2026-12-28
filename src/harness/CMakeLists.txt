add_library(gentest_harness_client STATIC channel.cpp)
add_library(gentest::harness_client ALIAS gentest_harness_client)
set_target_properties(gentest_harness_client PROPERTIES EXPORT_NAME harness_client POSITION_INDEPENDENT_CODE ON
    SPDX_LICENSE "${gentest_SPDX_LICENSE}")
target_compile_features(gentest_harness_client PUBLIC cxx_std_20)
target_link_libraries(gentest_harness_client PUBLIC Threads::Threads)
target_sources(gentest_harness_client PUBLIC FILE_SET public_headers TYPE HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/harness_client.h)

# Sessions run this program inside their private namespaces, so it is built for
# the target like the tests, not for the build host.
add_executable(gentest_harness_supervisor supervisor.cpp)
add_executable(gentest::harness_supervisor ALIAS gentest_harness_supervisor)
set_target_properties(gentest_harness_supervisor PROPERTIES EXPORT_NAME harness_supervisor
    SPDX_LICENSE "${gentest_SPDX_LICENSE}")
target_link_libraries(gentest_harness_supervisor PRIVATE gentest_harness_client)

add_library(gentest_harness STATIC session.cpp)
add_library(gentest::harness ALIAS gentest_harness)
set_target_properties(gentest_harness PROPERTIES EXPORT_NAME harness POSITION_INDEPENDENT_CODE ON
    SPDX_LICENSE "${gentest_SPDX_LICENSE}")
target_link_libraries(gentest_harness PUBLIC gentest_harness_client gentest_notifications_linux ${PROJECT_NAME})
target_sources(gentest_harness PUBLIC FILE_SET public_headers TYPE HEADERS
    BASE_DIRS ${PROJECT_SOURCE_DIR}/include FILES ${PROJECT_SOURCE_DIR}/include/gentest/harness.h)

# Tell consumers which supervisor belongs to this library. CPS metadata can't
# hold this expression, so gentestConfig.cmake adds it for an installed package.
target_compile_definitions(gentest_harness INTERFACE
    "$<BUILD_INTERFACE:GENTEST_HARNESS_SUPERVISOR=\"$<TARGET_FILE:gentest_harness_supervisor>\">")
add_dependencies(gentest_harness gentest_harness_supervisor)
