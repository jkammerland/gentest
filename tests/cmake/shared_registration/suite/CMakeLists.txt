if(SIBLING_IMPORTS)
    find_package(gentest CONFIG REQUIRED)
endif()

add_executable(${suite} main.cpp)

# Both target_link_libraries signatures must work with automatic registration.
if(suite STREQUAL "first")
    target_link_libraries(${suite} gentest::gentest)
    set(count ${FIRST_COUNT})
else()
    target_link_libraries(${suite} PRIVATE gentest::gentest)
    set(count 13)
    if(SECOND_MODE STREQUAL "no-exceptions")
        target_compile_options(${suite} PRIVATE -fno-exceptions)
    elseif(NOT SECOND_MODE STREQUAL "matching")
        set_property(TARGET ${suite} PROPERTY CXX_STANDARD 23)
    endif()
endif()

set(interfaces cases.cppm fallback.cppm)
math(EXPR extra_count "${count} - 2")
foreach(index RANGE 1 ${extra_count})
    file(CONFIGURE OUTPUT "${CMAKE_CURRENT_SOURCE_DIR}/extra${index}.cppm" CONTENT [=[
export module extra@index@;

export [[gentest::test]] void extra_case_@index@() {}
]=] @ONLY)
    list(APPEND interfaces "extra${index}.cppm")
endforeach()

target_sources(${suite} PRIVATE FILE_SET cases TYPE CXX_MODULES FILES ${interfaces})
gentest_attach_codegen(${suite} MODULE_REGISTRATION FILE_SET cases
    OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated")
