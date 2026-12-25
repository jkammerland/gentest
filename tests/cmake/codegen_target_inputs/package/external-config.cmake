# Stands for an external project. Nothing but add_dependencies() connects the
# imported library with the target that writes its header.
set(dir "${CMAKE_CURRENT_BINARY_DIR}/external")
file(MAKE_DIRECTORY "${dir}")
add_custom_command(
    OUTPUT "${dir}/external.hpp"
    COMMAND "${CMAKE_COMMAND}" -E copy "${CMAKE_CURRENT_LIST_DIR}/../generated.hpp.in" "${dir}/external.hpp"
    VERBATIM)
add_custom_target(external_build DEPENDS "${dir}/external.hpp")

add_library(external::headers INTERFACE IMPORTED)
target_include_directories(external::headers INTERFACE "${dir}")
add_dependencies(external::headers external_build)
add_library(external::api INTERFACE IMPORTED)
target_link_libraries(external::api INTERFACE external::headers wrapped_producer)
add_library(external::alias ALIAS external::headers)
