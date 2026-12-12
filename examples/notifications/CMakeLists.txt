if(TARGET gentest_notifications_linux)
    add_executable(gentest_notifications_example service.cpp)
    target_link_libraries(gentest_notifications_example PRIVATE gentest::notifications_linux)
endif()

add_executable(gentest_native_notifications_example native.cpp)
target_link_libraries(gentest_native_notifications_example PRIVATE gentest::notifications_native)
