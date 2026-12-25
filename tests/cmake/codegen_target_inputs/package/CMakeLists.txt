find_package(external CONFIG REQUIRED PATHS "${CMAKE_CURRENT_SOURCE_DIR}" NO_DEFAULT_PATH)

gentest_add_mocks(package_mocks DEFS service.hpp HEADER_NAME package_mocks.hpp LINK_LIBRARIES external::alias)
add_executable(package_tests ../empty.cpp suite.hpp)
gentest_attach_codegen(package_tests)
target_link_libraries(package_tests PRIVATE gentest::gentest_main external::api)
