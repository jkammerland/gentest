add_executable(unit_tests suite.cpp suite.hpp)
set_source_files_properties(suite.cpp PROPERTIES COMPILE_DEFINITIONS UNIT_EXTRA=1)
