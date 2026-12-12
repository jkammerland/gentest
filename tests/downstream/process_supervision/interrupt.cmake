cmake_minimum_required(VERSION 3.31)
set(CTEST_SOURCE_DIRECTORY "${CMAKE_CURRENT_LIST_DIR}")
set(CTEST_SITE "localhost")
set(CTEST_BUILD_NAME "shared-service")
ctest_start(Experimental)
ctest_test(INCLUDE "^service/client/first$" EXCLUDE_FIXTURE_CLEANUP "^worker$" RETURN_VALUE result)
if(NOT result EQUAL 0)
    message(FATAL_ERROR "The client failed before the interruption")
endif()

# ctest_test has reaped the client. Park CTest itself until the controller
# kills it so the interruption cannot strand a test executable.
file(WRITE "${CTEST_BINARY_DIRECTORY}/$ENV{SERVICE_TEST_DIR}/interrupt" "")
ctest_sleep(15)
message(FATAL_ERROR "CTest was never interrupted")
