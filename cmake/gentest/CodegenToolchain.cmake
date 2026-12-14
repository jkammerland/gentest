include_guard(GLOBAL)

function(_gentest_get_host_executable_suffix out_suffix)
    set(_gentest_suffix "")
    if(CMAKE_HOST_WIN32)
        set(_gentest_suffix ".exe")
    endif()
    set(${out_suffix} "${_gentest_suffix}" PARENT_SCOPE)
endfunction()

function(_gentest_collect_cross_codegen_clang_args out_var)
    set(_gentest_args "")
    if(CMAKE_CROSSCOMPILING)
        if(CMAKE_CXX_COMPILER_TARGET)
            list(APPEND _gentest_args "--target=${CMAKE_CXX_COMPILER_TARGET}")
        elseif(CMAKE_C_COMPILER_TARGET)
            list(APPEND _gentest_args "--target=${CMAKE_C_COMPILER_TARGET}")
        endif()

        if(CMAKE_SYSROOT)
            list(APPEND _gentest_args "--sysroot=${CMAKE_SYSROOT}")
        endif()

        set(_gentest_cross_compiler "")
        if(CMAKE_CXX_COMPILER)
            set(_gentest_cross_compiler "${CMAKE_CXX_COMPILER}")
        elseif(CMAKE_C_COMPILER)
            set(_gentest_cross_compiler "${CMAKE_C_COMPILER}")
        endif()

        if(_gentest_cross_compiler AND IS_ABSOLUTE "${_gentest_cross_compiler}")
            get_filename_component(_gentest_cross_compiler_dir "${_gentest_cross_compiler}" DIRECTORY)
            get_filename_component(_gentest_cross_toolchain_root "${_gentest_cross_compiler_dir}" DIRECTORY)
            if(EXISTS "${_gentest_cross_toolchain_root}")
                list(APPEND _gentest_args "--gcc-toolchain=${_gentest_cross_toolchain_root}")
            endif()
            unset(_gentest_cross_toolchain_root)
            unset(_gentest_cross_compiler_dir)
        endif()
        unset(_gentest_cross_compiler)
    endif()

    set(${out_var} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_collect_common_codegen_clang_args out_var)
    set(_gentest_args -DGENTEST_CODEGEN=1)
    _gentest_collect_cross_codegen_clang_args(_gentest_cross_codegen_clang_args)
    list(APPEND _gentest_args ${_gentest_cross_codegen_clang_args})
    if(GENTEST_CODEGEN_DEFAULT_CLANG_ARGS AND NOT GENTEST_CODEGEN_DEFAULT_CLANG_ARGS STREQUAL "")
        list(APPEND _gentest_args ${GENTEST_CODEGEN_DEFAULT_CLANG_ARGS})
    endif()
    if(GENTEST_CLANG_ARGS)
        list(APPEND _gentest_args ${GENTEST_CLANG_ARGS})
    endif()
    set(${out_var} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_collect_common_codegen_system_include_args out_var)
    set(_gentest_args "")
    set(_gentest_system_includes "${CMAKE_CXX_STANDARD_INCLUDE_DIRECTORIES}")
    if(_gentest_system_includes STREQUAL "" AND CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES)
        set(_gentest_system_includes "${CMAKE_CXX_IMPLICIT_INCLUDE_DIRECTORIES}")
    endif()
    if(_gentest_system_includes)
        foreach(_gentest_inc_dir ${_gentest_system_includes})
            list(APPEND _gentest_args -isystem "${_gentest_inc_dir}")
        endforeach()
    endif()
    set(${out_var} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_resolve_codegen_program_candidate out_var candidate)
    if("${candidate}" STREQUAL "")
        set(${out_var} "" PARENT_SCOPE)
        return()
    endif()

    if(EXISTS "${candidate}" AND NOT IS_DIRECTORY "${candidate}")
        set(${out_var} "${candidate}" PARENT_SCOPE)
        return()
    endif()

    if(NOT IS_ABSOLUTE "${candidate}" AND NOT "${candidate}" MATCHES "[/\\\\]")
        unset(_gentest_codegen_resolved_program CACHE)
        unset(_gentest_codegen_resolved_program)
        find_program(_gentest_codegen_resolved_program NAMES "${candidate}" NO_CACHE)
        if(_gentest_codegen_resolved_program)
            set(${out_var} "${_gentest_codegen_resolved_program}" PARENT_SCOPE)
            return()
        endif()
    endif()

    set(${out_var} "" PARENT_SCOPE)
endfunction()

function(_gentest_append_adjacent_scan_deps_candidates list_var executable)
    if("${executable}" STREQUAL "")
        set(${list_var} "${${list_var}}" PARENT_SCOPE)
        return()
    endif()

    get_filename_component(_gentest_tool_dir "${executable}" DIRECTORY)
    get_filename_component(_gentest_tool_name "${executable}" NAME_WE)
    string(REGEX MATCH "[0-9]+$" _gentest_tool_version "${_gentest_tool_name}")
    _gentest_get_host_executable_suffix(_gentest_host_executable_suffix)

    set(_gentest_candidates "${${list_var}}")
    if(NOT "${_gentest_tool_version}" STREQUAL "")
        list(APPEND _gentest_candidates
            "${_gentest_tool_dir}/clang-scan-deps-${_gentest_tool_version}${_gentest_host_executable_suffix}")
    endif()
    list(APPEND _gentest_candidates "${_gentest_tool_dir}/clang-scan-deps${_gentest_host_executable_suffix}")
    set(${list_var} "${_gentest_candidates}" PARENT_SCOPE)
endfunction()

function(_gentest_select_scan_deps_candidates out_var)
    # Share candidate discovery between host-codegen and target-compiler roles.
    # Each caller supplies only the role's explicit/adjacent candidates.
    set(_gentest_candidates ${ARGN})
    if(DEFINED LLVM_VERSION_MAJOR AND NOT "${LLVM_VERSION_MAJOR}" STREQUAL "")
        list(APPEND _gentest_candidates "clang-scan-deps-${LLVM_VERSION_MAJOR}")
    elseif(LLVM_PACKAGE_VERSION MATCHES "^([0-9]+)")
        list(APPEND _gentest_candidates "clang-scan-deps-${CMAKE_MATCH_1}")
    endif()
    list(APPEND _gentest_candidates
        clang-scan-deps-23 clang-scan-deps-22 clang-scan-deps-21
        clang-scan-deps-20 clang-scan-deps-19 clang-scan-deps)
    list(REMOVE_DUPLICATES _gentest_candidates)
    foreach(_gentest_candidate IN LISTS _gentest_candidates)
        if(NOT IS_ABSOLUTE "${_gentest_candidate}" AND NOT "${_gentest_candidate}" MATCHES "[/\\\\]")
            unset(_gentest_resolved_scan_deps)
            find_program(_gentest_resolved_scan_deps NAMES "${_gentest_candidate}"
                PATHS ENV PATH NO_DEFAULT_PATH NO_CACHE)
        else()
            _gentest_resolve_codegen_program_candidate(_gentest_resolved_scan_deps "${_gentest_candidate}")
        endif()
        if(_gentest_resolved_scan_deps)
            set(${out_var} "${_gentest_resolved_scan_deps}" PARENT_SCOPE)
            return()
        endif()
    endforeach()
    set(${out_var} "" PARENT_SCOPE)
endfunction()

function(_gentest_resolve_codegen_clang_scan_deps out_var)
    # Explicit wiring wins. Keep invalid explicit paths intact so the build
    # reports the selected host-tool path instead of silently choosing another
    # LLVM installation.
    set(_gentest_explicit_scan_deps "${GENTEST_CODEGEN_CLANG_SCAN_DEPS}")
    if("${_gentest_explicit_scan_deps}" STREQUAL ""
       AND DEFINED ENV{GENTEST_CODEGEN_CLANG_SCAN_DEPS}
       AND NOT "$ENV{GENTEST_CODEGEN_CLANG_SCAN_DEPS}" STREQUAL "")
        set(_gentest_explicit_scan_deps "$ENV{GENTEST_CODEGEN_CLANG_SCAN_DEPS}")
    endif()
    if(NOT "${_gentest_explicit_scan_deps}" STREQUAL "")
        _gentest_resolve_codegen_program_candidate(_gentest_resolved_scan_deps "${_gentest_explicit_scan_deps}")
        if(NOT "${_gentest_resolved_scan_deps}" STREQUAL "")
            set(${out_var} "${_gentest_resolved_scan_deps}" PARENT_SCOPE)
        else()
            set(${out_var} "${_gentest_explicit_scan_deps}" PARENT_SCOPE)
        endif()
        return()
    endif()

    if(DEFINED CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS
       AND NOT "${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}" STREQUAL ""
       AND NOT "${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}" MATCHES "-NOTFOUND$")
        _gentest_resolve_codegen_program_candidate(
            _gentest_resolved_scan_deps "${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}")
        if(NOT "${_gentest_resolved_scan_deps}" STREQUAL "")
            set(${out_var} "${_gentest_resolved_scan_deps}" PARENT_SCOPE)
        else()
            set(${out_var} "${CMAKE_CXX_COMPILER_CLANG_SCAN_DEPS}" PARENT_SCOPE)
        endif()
        return()
    endif()

    set(_gentest_candidates "")
    _gentest_append_adjacent_scan_deps_candidates(_gentest_candidates "${GENTEST_CODEGEN_HOST_CLANG}")
    _gentest_append_adjacent_scan_deps_candidates(_gentest_candidates "${CMAKE_CXX_COMPILER}")
    if(DEFINED LLVM_TOOLS_BINARY_DIR AND NOT "${LLVM_TOOLS_BINARY_DIR}" STREQUAL "")
        _gentest_get_host_executable_suffix(_gentest_host_executable_suffix)
        list(APPEND _gentest_candidates "${LLVM_TOOLS_BINARY_DIR}/clang-scan-deps${_gentest_host_executable_suffix}")
    endif()

    _gentest_select_scan_deps_candidates(_gentest_resolved_scan_deps ${_gentest_candidates})
    set(${out_var} "${_gentest_resolved_scan_deps}" PARENT_SCOPE)
endfunction()

function(_gentest_append_codegen_module_context_args command_var target clang_scan_deps)
    set(_gentest_command "${${command_var}}")
    if(DEFINED GENTEST_CODEGEN_JOBS AND NOT "${GENTEST_CODEGEN_JOBS}" STREQUAL "")
        list(APPEND _gentest_command "--jobs=${GENTEST_CODEGEN_JOBS}")
    endif()
    if(NOT "${clang_scan_deps}" STREQUAL "")
        list(APPEND _gentest_command --clang-scan-deps "${clang_scan_deps}")
    endif()
    if(NOT "${GENTEST_CODEGEN_HOST_CLANG}" STREQUAL "")
        list(APPEND _gentest_command --host-clang "${GENTEST_CODEGEN_HOST_CLANG}")
    endif()
    list(APPEND _gentest_command ${ARGN}
        "$<$<BOOL:$<TARGET_PROPERTY:${target},GENTEST_CODEGEN_EXTERNAL_MODULE_SOURCE_ARGS>>:$<TARGET_PROPERTY:${target},GENTEST_CODEGEN_EXTERNAL_MODULE_SOURCE_ARGS>>")
    set(${command_var} "${_gentest_command}" PARENT_SCOPE)
endfunction()

function(_gentest_make_codegen_target_id target out_var)
    string(MAKE_C_IDENTIFIER "${target}" _gentest_identifier)
    string(SHA256 _gentest_target_hash "${target}")
    string(SUBSTRING "${_gentest_target_hash}" 0 12 _gentest_target_hash)
    set(${out_var} "${_gentest_identifier}_${_gentest_target_hash}" PARENT_SCOPE)
endfunction()

function(_gentest_make_codegen_command_launcher executable out_command)
    set(_gentest_command "${executable}")
    set(${out_command} "${_gentest_command}" PARENT_SCOPE)
endfunction()

function(_gentest_normalize_path_and_key input_path base_dir out_abs out_key)
    set(_gentest_path "${input_path}")
    cmake_path(ABSOLUTE_PATH _gentest_path BASE_DIRECTORY "${base_dir}" NORMALIZE OUTPUT_VARIABLE _gentest_abs)

    set(_gentest_key "${_gentest_abs}")
    if(WIN32)
        string(TOLOWER "${_gentest_key}" _gentest_key)
    endif()

    set(${out_abs} "${_gentest_abs}" PARENT_SCOPE)
    set(${out_key} "${_gentest_key}" PARENT_SCOPE)
endfunction()


# Probe each separately installed host tool only once per configure.
function(_gentest_probe_incremental executable out)
    string(SHA256 _key "${executable}")
    set(_property "_gentest_incremental_${_key}")
    get_property(_known GLOBAL PROPERTY "${_property}" SET)
    if(NOT _known)
        execute_process(COMMAND "${executable}" --help
            RESULT_VARIABLE _rc OUTPUT_VARIABLE _help ERROR_QUIET)
        if(_rc STREQUAL "0" AND _help MATCHES "--incremental[ \t]")
            set_property(GLOBAL PROPERTY "${_property}" TRUE)
        else()
            set_property(GLOBAL PROPERTY "${_property}" FALSE)
        endif()
    endif()
    get_property(_supported GLOBAL PROPERTY "${_property}")
    set(${out} "${_supported}" PARENT_SCOPE)
endfunction()

function(_gentest_supports_incremental target executable out)
    if(NOT target)
        _gentest_probe_incremental("${executable}" _supported)
    else()
        get_target_property(_imported "${target}" IMPORTED)
        if(NOT _imported)
            # Build-tree tools advertise support before the executable exists.
            get_target_property(_supported "${target}" GENTEST_SUPPORTS_INCREMENTAL)
        else()
            # A multi-config target may select a different host tool per configuration.
            set(_configs ${CMAKE_CONFIGURATION_TYPES} ${CMAKE_BUILD_TYPE})
            if(NOT _configs)
                set(_configs NOCONFIG)
            endif()
            foreach(_config IN LISTS _configs)
                string(TOUPPER "${_config}" _config)
                get_target_property(_tool "${target}" "LOCATION_${_config}")
                _gentest_probe_incremental("${_tool}" _supported)
                if(NOT _supported)
                    break()
                endif()
            endforeach()
        endif()
    endif()
    set(${out} "${_supported}" PARENT_SCOPE)
endfunction()

function(_gentest_resolve_codegen_backend)
    set(one_value_args TARGET OUT_CODEGEN_TARGET OUT_CODEGEN_EXECUTABLE OUT_CODEGEN_BACKEND_KIND)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "" ${ARGN})

    _gentest_find_installed_tool(_gentest_installed_codegen gentest_codegen)

    set(_gentest_codegen_target "")
    set(_gentest_codegen_executable "")
    set(_gentest_codegen_backend_kind "")
    if(CMAKE_CROSSCOMPILING AND NOT GENTEST_CODEGEN_EXECUTABLE AND NOT GENTEST_CODEGEN_TARGET)
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): cross-compiling requires a host gentest_codegen. "
            "Set -DGENTEST_CODEGEN_EXECUTABLE=<path> or -DGENTEST_CODEGEN_TARGET=<imported-executable-target>.")
    endif()
    if(GENTEST_CODEGEN_EXECUTABLE)
        if(NOT EXISTS "${GENTEST_CODEGEN_EXECUTABLE}" OR IS_DIRECTORY "${GENTEST_CODEGEN_EXECUTABLE}")
            message(FATAL_ERROR
                "gentest_attach_codegen(${GENTEST_TARGET}): GENTEST_CODEGEN_EXECUTABLE='${GENTEST_CODEGEN_EXECUTABLE}' does not exist "
                "or is not a file")
        endif()
        set(_gentest_codegen_executable "${GENTEST_CODEGEN_EXECUTABLE}")
        set(_gentest_codegen_backend_kind "explicit_executable")
    elseif(GENTEST_CODEGEN_TARGET)
        if(NOT TARGET ${GENTEST_CODEGEN_TARGET})
            message(FATAL_ERROR "gentest_attach_codegen: GENTEST_CODEGEN_TARGET='${GENTEST_CODEGEN_TARGET}' does not exist")
        endif()
        get_target_property(_gentest_target_imported "${GENTEST_CODEGEN_TARGET}" IMPORTED)
        if(CMAKE_CROSSCOMPILING AND NOT _gentest_target_imported)
            message(FATAL_ERROR
                "gentest_attach_codegen(${GENTEST_TARGET}): GENTEST_CODEGEN_TARGET='${GENTEST_CODEGEN_TARGET}' must be an imported "
                "executable target when cross-compiling so the host tool can run during configure-time inspection and build-time "
                "generation. Use -DGENTEST_CODEGEN_EXECUTABLE=<path> for ordinary build-tree targets, or provide an imported host-tool "
                "target.")
        endif()
        set(_gentest_codegen_target "${GENTEST_CODEGEN_TARGET}")
        set(_gentest_codegen_executable $<TARGET_FILE:${GENTEST_CODEGEN_TARGET}>)
        set(_gentest_codegen_backend_kind "explicit_target")
    elseif(TARGET gentest_codegen)
        set(_gentest_codegen_target gentest_codegen)
        set(_gentest_codegen_executable $<TARGET_FILE:gentest_codegen>)
        set(_gentest_codegen_backend_kind "in_tree_target")
    elseif(NOT _gentest_installed_codegen STREQUAL "")
        set(_gentest_codegen_executable "${_gentest_installed_codegen}")
        set(_gentest_codegen_backend_kind "installed_executable")
    else()
        message(FATAL_ERROR
            "gentest_attach_codegen: no gentest code generator available. "
            "Enable -DGENTEST_BUILD_CODEGEN=ON for a native source build, or select a host tool with "
            "-DGENTEST_CODEGEN_EXECUTABLE=<path> or -DGENTEST_CODEGEN_TARGET=<executable-target>.")
    endif()

    set(${GENTEST_OUT_CODEGEN_TARGET} "${_gentest_codegen_target}" PARENT_SCOPE)
    set(${GENTEST_OUT_CODEGEN_EXECUTABLE} "${_gentest_codegen_executable}" PARENT_SCOPE)
    if(GENTEST_OUT_CODEGEN_BACKEND_KIND)
        set(${GENTEST_OUT_CODEGEN_BACKEND_KIND} "${_gentest_codegen_backend_kind}" PARENT_SCOPE)
    endif()
endfunction()

function(_gentest_find_installed_tool out_executable name)
    set(_gentest_installed_tool "")
    # InstallLayout.cmake is generated by gentest's install rules and exists
    # only next to an installed copy of this file, so a source-tree helper
    # never probes outside the repository. It locates the tool relative to this
    # installation for any CMAKE_INSTALL_DATADIR depth. PACKAGE_PREFIX_DIR is
    # not usable here: when gentest_attach_codegen() runs it is either unset or
    # names the prefix of whichever package config is being loaded.
    set(_gentest_install_layout "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/InstallLayout.cmake")
    if(NOT CMAKE_CROSSCOMPILING AND EXISTS "${_gentest_install_layout}")
        set(_gentest_installed_tool_bindir "")
        include("${_gentest_install_layout}")
        if(NOT "${_gentest_installed_tool_bindir}" STREQUAL "")
            _gentest_get_host_executable_suffix(_gentest_host_executable_suffix)
            cmake_path(SET _gentest_candidate NORMALIZE
                "${_gentest_installed_tool_bindir}/${name}${_gentest_host_executable_suffix}")
            if(EXISTS "${_gentest_candidate}" AND NOT IS_DIRECTORY "${_gentest_candidate}")
                set(_gentest_installed_tool "${_gentest_candidate}")
            endif()
        endif()
    endif()

    set(${out_executable} "${_gentest_installed_tool}" PARENT_SCOPE)
endfunction()
