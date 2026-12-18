get_filename_component(target "${CMAKE_CURRENT_SOURCE_DIR}" NAME)
file(GLOB bodies "gentest_cases_*.cpp")
file(GLOB interfaces "gentest_cases_*.cppm")
add_executable(${target} ${bodies})
set_target_properties(${target} PROPERTIES OUTPUT_NAME gentest_scale)
target_sources(${target} PRIVATE FILE_SET cases TYPE CXX_MODULES FILES ${interfaces})
target_link_libraries(${target} PRIVATE gentest::gentest_main gentest::gentest)

gentest_attach_codegen(${target} MODULE_REGISTRATION FILE_SET cases)
