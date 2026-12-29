cmake_minimum_required(VERSION 3.31)
project(notifications_example LANGUAGES CXX)

include(CTest)
find_package(gentest CONFIG REQUIRED)

# Works on Linux, macOS and Windows.
add_executable(native_watchdog native.cpp)
target_link_libraries(native_watchdog PRIVATE gentest::notifications_native)
add_test(NAME notifications/native COMMAND native_watchdog)
add_test(NAME notifications/native_stall COMMAND native_watchdog --stall)
set_tests_properties(notifications/native_stall PROPERTIES
    PASS_REGULAR_EXPRESSION "request validated no observed progress")

# Uses the Linux process descriptors directly.
if(TARGET gentest::notifications_linux)
    add_executable(linux_watchdog service.cpp)
    target_link_libraries(linux_watchdog PRIVATE gentest::notifications_linux)
    add_test(NAME notifications/linux COMMAND linux_watchdog)
    add_test(NAME notifications/linux_stall COMMAND linux_watchdog --stall)
    set_tests_properties(notifications/linux_stall PROPERTIES
        PASS_REGULAR_EXPRESSION "example service no observed progress")
endif()
