add_executable(${suite} main.cpp)
target_sources(${suite} PRIVATE FILE_SET cases TYPE CXX_MODULES
    FILES cases.cppm)
target_link_libraries(${suite} PRIVATE gentest::gentest)

# The registration target supplies the C++23 requirement to this consumer.
if(suite STREQUAL "second")
    set_property(TARGET ${suite} PROPERTY CXX_STANDARD 20)
endif()

set(options)
if(INVALID_CASE STREQUAL "wrong_target")
    list(APPEND options REGISTRATION_MODULE gentest::gentest_runtime)
elseif(INVALID_CASE STREQUAL "missing_target")
    list(APPEND options REGISTRATION_MODULE)
elseif(NOT suite STREQUAL "ordinary")
    list(APPEND options REGISTRATION_MODULE test_support)
endif()
gentest_attach_codegen(${suite} MODULE_REGISTRATION FILE_SET cases ${options}
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
