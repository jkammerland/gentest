# CMake generates duplicate Ninja rules when sibling directories import
# separate copies of the same module target. Share the complete export set
# because CMake rejects a partially defined set on the next find_package.
if(NOT TARGET gentest::gentest AND CMAKE_GENERATOR MATCHES "^Ninja")
    function(_gentest_share_imported_modules)
        get_target_property(_modules gentest::gentest INTERFACE_CXX_MODULE_SETS)
        if(NOT _modules)
            return()
        endif()

        get_property(_imports DIRECTORY PROPERTY IMPORTED_TARGETS)
        foreach(_name IN ITEMS gentest gentest_main gentest_runtime registration process
                               notifications notifications_linux notifications_native)
            if("gentest::${_name}" IN_LIST _imports)
                set_property(TARGET gentest::${_name} PROPERTY IMPORTED_GLOBAL TRUE)
            endif()
        endforeach()
    endfunction()

    # The package helper includes this hook before the exported targets.
    cmake_language(DEFER CALL _gentest_share_imported_modules)
endif()
