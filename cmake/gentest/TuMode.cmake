include_guard(GLOBAL)

function(_gentest_configure_output_dir output_root out_dir)
    if(CMAKE_CONFIGURATION_TYPES)
        set(${out_dir} "${output_root}/$<CONFIG>" PARENT_SCOPE)
    else()
        set(${out_dir} "${output_root}" PARENT_SCOPE)
    endif()
endfunction()

# Fallback for separately supplied tools without --filter-compdb.
function(_gentest_write_multi_config_compdb_filter_script out_script)
    set(_gentest_script_dir "${CMAKE_BINARY_DIR}/CMakeFiles/gentest")
    set(_gentest_script "${_gentest_script_dir}/FilterCompileCommands.cmake")
    file(MAKE_DIRECTORY "${_gentest_script_dir}")
    file(GENERATE OUTPUT "${_gentest_script}" CONTENT [=[
if(NOT DEFINED INPUT OR NOT EXISTS "${INPUT}")
    message(FATAL_ERROR "gentest: compilation database does not exist: '${INPUT}'")
endif()
if(NOT DEFINED OUTPUT OR "${OUTPUT}" STREQUAL "")
    message(FATAL_ERROR "gentest: filtered compilation database OUTPUT is required")
endif()
if(NOT DEFINED CONFIG OR "${CONFIG}" STREQUAL "")
    message(FATAL_ERROR "gentest: filtered compilation database CONFIG is required")
endif()

file(READ "${INPUT}" _gentest_compdb_json)
string(JSON _gentest_entry_count ERROR_VARIABLE _gentest_json_error LENGTH "${_gentest_compdb_json}")
if(_gentest_json_error)
    message(FATAL_ERROR "gentest: failed to parse '${INPUT}': ${_gentest_json_error}")
endif()

set(_gentest_filtered_json "[\n")
set(_gentest_filtered_count 0)
if(_gentest_entry_count GREATER 0)
    math(EXPR _gentest_last_entry "${_gentest_entry_count} - 1")
    foreach(_gentest_idx RANGE 0 ${_gentest_last_entry})
        string(JSON _gentest_entry GET "${_gentest_compdb_json}" ${_gentest_idx})
        string(JSON _gentest_entry_output ERROR_VARIABLE _gentest_output_error GET "${_gentest_compdb_json}" ${_gentest_idx} output)
        if(_gentest_output_error)
            set(_gentest_entry_output "")
        endif()
        string(REPLACE "\\" "/" _gentest_entry_output "${_gentest_entry_output}")
        if(_gentest_entry_output MATCHES "(^|/)(CMakeFiles/[^/]+[.]dir|[.]o/[^/]+)/([^/]+)/")
            if(NOT CMAKE_MATCH_3 STREQUAL CONFIG)
                continue()
            endif()
        else()
            string(FIND "${_gentest_entry_output}" "/${CONFIG}/" _gentest_config_pos)
            if(_gentest_config_pos EQUAL -1)
                continue()
            endif()
        endif()
        if(_gentest_filtered_count GREATER 0)
            string(APPEND _gentest_filtered_json ",\n")
        endif()
        string(APPEND _gentest_filtered_json "${_gentest_entry}")
        math(EXPR _gentest_filtered_count "${_gentest_filtered_count} + 1")
    endforeach()
endif()
string(APPEND _gentest_filtered_json "\n]\n")

if(_gentest_filtered_count EQUAL 0)
    message(FATAL_ERROR "gentest: '${INPUT}' has no compile commands for configuration '${CONFIG}'")
endif()
get_filename_component(_gentest_output_dir "${OUTPUT}" DIRECTORY)
file(MAKE_DIRECTORY "${_gentest_output_dir}")
# CMake can refresh the input timestamp without changing any commands.
if(EXISTS "${OUTPUT}")
    file(READ "${OUTPUT}" _gentest_existing_json)
    if(_gentest_existing_json STREQUAL _gentest_filtered_json)
        return()
    endif()
endif()
file(WRITE "${OUTPUT}" "${_gentest_filtered_json}")
]=])
    set(${out_script} "${_gentest_script}" PARENT_SCOPE)
endfunction()

function(_gentest_shared_compdb codegen_target executable out_path)
    set(_output_dir "${CMAKE_BINARY_DIR}/CMakeFiles/gentest/compdb")
    if(CMAKE_GENERATOR STREQUAL "Ninja Multi-Config")
        string(APPEND _output_dir "/$<CONFIG>")
    endif()
    set(_output "${_output_dir}/compile_commands.json")
    set(${out_path} "${_output}" PARENT_SCOPE)
    if(TARGET _gentest_config_compile_commands)
        return()
    endif()

    set(_input "${CMAKE_BINARY_DIR}/compile_commands.json")
    set(_depends "${_input}")
    if(CMAKE_GENERATOR STREQUAL "Ninja Multi-Config")
        _gentest_supports_codegen_option(filter-compdb "${codegen_target}" "${executable}" _can_filter)
        if(_can_filter)
            set(_command "${executable}" "--filter-compdb=$<CONFIG>" --compdb "${CMAKE_BINARY_DIR}" --output-dir "${_output_dir}")
            list(APPEND _depends "${executable}")
        else()
            _gentest_write_multi_config_compdb_filter_script(_script)
            set(_command "${CMAKE_COMMAND}" "-DINPUT=${_input}" "-DOUTPUT=${_output}" "-DCONFIG=$<CONFIG>" -P "${_script}")
            list(APPEND _depends "${_script}")
        endif()
    else()
        set(_command "${CMAKE_COMMAND}" -E copy_if_different "${_input}" "${_output}")
    endif()

    # Publish one rule to sibling directories. Consumers also depend on the
    # file so Ninja can suppress codegen when the selected commands are identical.
    add_custom_command(
        OUTPUT "${_output}"
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_output_dir}"
        COMMAND ${_command}
        DEPENDS ${_depends}
        COMMENT "Selecting $<CONFIG> compile commands for gentest"
        VERBATIM)
    add_custom_target(_gentest_config_compile_commands DEPENDS "${_output}")
endfunction()

function(_gentest_resolve_synthetic_cxx_standard target out_standard out_extensions)
    get_target_property(_gentest_standard ${target} CXX_STANDARD)
    if(NOT _gentest_standard OR _gentest_standard MATCHES "-NOTFOUND$")
        set(_gentest_standard 20)
    endif()
    if(NOT _gentest_standard MATCHES "^[0-9]+$" OR _gentest_standard LESS 20)
        set(_gentest_standard 20)
    endif()

    get_target_property(_gentest_extensions ${target} CXX_EXTENSIONS)
    if(NOT _gentest_extensions OR _gentest_extensions MATCHES "-NOTFOUND$")
        if(DEFINED CMAKE_CXX_EXTENSIONS)
            set(_gentest_extensions "${CMAKE_CXX_EXTENSIONS}")
        else()
            set(_gentest_extensions OFF)
        endif()
    endif()

    set(${out_standard} "${_gentest_standard}" PARENT_SCOPE)
    set(${out_extensions} "${_gentest_extensions}" PARENT_SCOPE)
endfunction()

function(_gentest_cxx_standard_context_flag out_flag standard extensions)
    if(CMAKE_CXX_COMPILER_FRONTEND_VARIANT STREQUAL "MSVC")
        # clang-cl ignores /std:c++23. Forward the exact dialect without changing
        # C++20, whose native /std: spelling must match the compile database.
        if(CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND standard EQUAL 23)
            set(_flag "-clang:-std=c++23")
        else()
            set(_flag "/std:c++${standard}")
        endif()
    elseif(extensions)
        set(_flag "-std=gnu++${standard}")
    else()
        set(_flag "-std=c++${standard}")
    endif()
    set(${out_flag} "${_flag}" PARENT_SCOPE)
endfunction()

function(_gentest_append_cxx_standard_context_arg args_var target)
    set(_gentest_args "${${args_var}}")
    _gentest_resolve_synthetic_cxx_standard(${target} _gentest_standard _gentest_extensions)
    _gentest_cxx_standard_context_flag(_gentest_standard_arg ${_gentest_standard} "${_gentest_extensions}")

    # COMPILE_FEATURES gains linked INTERFACE_COMPILE_FEATURES only during
    # generator-expression evaluation, so defer dialect upgrades until then.
    get_property(_gentest_known_features GLOBAL PROPERTY CMAKE_CXX_KNOWN_FEATURES)
    set(_gentest_known_standards "")
    foreach(_gentest_feature IN LISTS _gentest_known_features)
        if(_gentest_feature MATCHES "^cxx_std_([0-9]+)$" AND CMAKE_MATCH_1 GREATER _gentest_standard)
            list(APPEND _gentest_known_standards "${CMAKE_MATCH_1}")
        endif()
    endforeach()
    list(REMOVE_DUPLICATES _gentest_known_standards)
    list(SORT _gentest_known_standards COMPARE NATURAL ORDER ASCENDING)
    foreach(_gentest_feature_standard IN LISTS _gentest_known_standards)
        _gentest_cxx_standard_context_flag(_feature_flag ${_gentest_feature_standard} "${_gentest_extensions}")
        set(_gentest_standard_arg
            "$<IF:$<IN_LIST:cxx_std_${_gentest_feature_standard},$<TARGET_PROPERTY:${target},COMPILE_FEATURES>>,${_feature_flag},${_gentest_standard_arg}>")
    endforeach()
    list(APPEND _gentest_args "${_gentest_standard_arg}")
    set(${args_var} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_append_synthetic_compile_context_args args_var target)
    set(_gentest_args "${${args_var}}")
    _gentest_append_cxx_standard_context_arg(_gentest_args ${target})
    list(APPEND _gentest_args
        "$<$<BOOL:$<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES>>:$<LIST:TRANSFORM,$<TARGET_PROPERTY:${target},INCLUDE_DIRECTORIES>,PREPEND,-I>>"
        "$<$<BOOL:$<TARGET_PROPERTY:${target},COMPILE_DEFINITIONS>>:$<LIST:TRANSFORM,$<TARGET_PROPERTY:${target},COMPILE_DEFINITIONS>,PREPEND,-D>>"
        "$<$<BOOL:$<TARGET_PROPERTY:${target},COMPILE_OPTIONS>>:$<TARGET_PROPERTY:${target},COMPILE_OPTIONS>>")
    set(${args_var} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_make_mock_domain_output_path input_path idx label out_path)
    get_filename_component(_gentest_domain_dir "${input_path}" DIRECTORY)
    get_filename_component(_gentest_domain_stem "${input_path}" NAME_WE)
    get_filename_component(_gentest_domain_ext "${input_path}" EXT)

    string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _gentest_domain_label "${label}")
    if(_gentest_domain_label STREQUAL "")
        set(_gentest_domain_label "domain")
    endif()
    if(NOT _gentest_domain_label STREQUAL "header")
        string(LENGTH "${_gentest_domain_label}" _gentest_domain_label_len)
        if(_gentest_domain_label_len GREATER 32)
            string(SUBSTRING "${_gentest_domain_label}" 0 16 _gentest_domain_prefix)
            string(SHA256 _gentest_domain_hash "${_gentest_domain_label}")
            string(SUBSTRING "${_gentest_domain_hash}" 0 8 _gentest_domain_hash8)
            set(_gentest_domain_label "${_gentest_domain_prefix}_${_gentest_domain_hash8}")
        endif()
    endif()

    set(_gentest_idx_str "${idx}")
    string(LENGTH "${_gentest_idx_str}" _gentest_idx_len)
    if(_gentest_idx_len LESS 4)
        math(EXPR _gentest_pad "4 - ${_gentest_idx_len}")
        string(REPEAT "0" ${_gentest_pad} _gentest_zeros)
        set(_gentest_idx_str "${_gentest_zeros}${_gentest_idx_str}")
    endif()

    set(${out_path}
        "${_gentest_domain_dir}/${_gentest_domain_stem}__domain_${_gentest_idx_str}_${_gentest_domain_label}${_gentest_domain_ext}"
        PARENT_SCOPE)
endfunction()

function(_gentest_make_module_wrapper_output_path output_dir input_tu idx out_path)
    get_filename_component(_gentest_module_stem "${input_tu}" NAME_WE)
    string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _gentest_module_stem "${_gentest_module_stem}")
    if(_gentest_module_stem STREQUAL "")
        set(_gentest_module_stem "tu")
    endif()
    _gentest_shorten_generated_stem("${_gentest_module_stem}" _gentest_module_stem)
    get_filename_component(_gentest_module_ext "${input_tu}" EXT)

    set(_gentest_idx_str "${idx}")
    string(LENGTH "${_gentest_idx_str}" _gentest_idx_len)
    if(_gentest_idx_len LESS 4)
        math(EXPR _gentest_pad "4 - ${_gentest_idx_len}")
        string(REPEAT "0" ${_gentest_pad} _gentest_zeros)
        set(_gentest_idx_str "${_gentest_zeros}${_gentest_idx_str}")
    endif()

    set(${out_path}
        "${output_dir}/tu_${_gentest_idx_str}_${_gentest_module_stem}.module.gentest${_gentest_module_ext}"
        PARENT_SCOPE)
endfunction()

function(_gentest_make_module_registration_output_path output_dir input_tu idx out_path)
    get_filename_component(_gentest_module_stem "${input_tu}" NAME_WE)
    string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _gentest_module_stem "${_gentest_module_stem}")
    if(_gentest_module_stem STREQUAL "")
        set(_gentest_module_stem "tu")
    endif()
    _gentest_shorten_generated_stem("${_gentest_module_stem}" _gentest_module_stem)

    set(_gentest_idx_str "${idx}")
    string(LENGTH "${_gentest_idx_str}" _gentest_idx_len)
    if(_gentest_idx_len LESS 4)
        math(EXPR _gentest_pad "4 - ${_gentest_idx_len}")
        string(REPEAT "0" ${_gentest_pad} _gentest_zeros)
        set(_gentest_idx_str "${_gentest_zeros}${_gentest_idx_str}")
    endif()

    set(${out_path}
        "${output_dir}/tu_${_gentest_idx_str}_${_gentest_module_stem}.registration.gentest.cpp"
        PARENT_SCOPE)
endfunction()

function(_gentest_shorten_generated_stem input_stem out_stem)
    set(_gentest_short_stem "${input_stem}")
    string(LENGTH "${_gentest_short_stem}" _gentest_short_stem_len)
    if(_gentest_short_stem_len GREATER 24)
        string(SUBSTRING "${_gentest_short_stem}" 0 16 _gentest_short_stem_prefix)
        string(MD5 _gentest_short_stem_hash "${_gentest_short_stem}")
        string(SUBSTRING "${_gentest_short_stem_hash}" 0 8 _gentest_short_stem_hash8)
        set(_gentest_short_stem "${_gentest_short_stem_prefix}_${_gentest_short_stem_hash8}")
    endif()
    set(${out_stem} "${_gentest_short_stem}" PARENT_SCOPE)
endfunction()

function(_gentest_copy_source_properties_to_generated_sources)
    set(options NO_IMPLICIT_SOURCE_DIR)
    set(one_value_args TARGET)
    set(multi_value_args TU_SOURCE_ENTRIES TUS GENERATED_SOURCES EXTRA_CPP)
    cmake_parse_arguments(GENTEST "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})

    # Source properties are scoped to the directory that created the target,
    # which need not be the one attaching codegen.
    set(_gentest_scope TARGET_DIRECTORY ${GENTEST_TARGET})

    set(_gentest_source_props COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES COMPILE_FLAGS CXX_SCAN_FOR_MODULES)
    set(_gentest_configs "")
    if(CMAKE_CONFIGURATION_TYPES)
        set(_gentest_configs ${CMAKE_CONFIGURATION_TYPES})
    elseif(CMAKE_BUILD_TYPE)
        set(_gentest_configs ${CMAKE_BUILD_TYPE})
    endif()
    foreach(_cfg IN LISTS _gentest_configs)
        string(TOUPPER "${_cfg}" _cfg_upper)
        foreach(_base IN ITEMS COMPILE_DEFINITIONS COMPILE_OPTIONS INCLUDE_DIRECTORIES COMPILE_FLAGS)
            list(APPEND _gentest_source_props "${_base}_${_cfg_upper}")
        endforeach()
    endforeach()
    list(REMOVE_DUPLICATES _gentest_source_props)

    list(LENGTH GENTEST_GENERATED_SOURCES _gentest_generated_count)
    math(EXPR _gentest_last "${_gentest_generated_count} - 1")
    foreach(_idx RANGE 0 ${_gentest_last})
        list(GET GENTEST_TU_SOURCE_ENTRIES ${_idx} _orig_entry)
        list(GET GENTEST_TUS ${_idx} _orig_abs)
        list(GET GENTEST_GENERATED_SOURCES ${_idx} _generated_cpp)

        foreach(_prop IN LISTS _gentest_source_props)
            get_source_file_property(_val "${_orig_entry}" ${_gentest_scope} ${_prop})
            if(_val STREQUAL "NOTFOUND")
                get_source_file_property(_val "${_orig_abs}" ${_gentest_scope} ${_prop})
            endif()
            if(NOT _val STREQUAL "NOTFOUND")
                set_source_files_properties("${_generated_cpp}" ${_gentest_scope} PROPERTIES ${_prop} "${_val}")
            endif()
        endforeach()

        get_filename_component(_orig_dir "${_orig_abs}" DIRECTORY)
        if(NOT GENTEST_NO_IMPLICIT_SOURCE_DIR AND NOT _orig_dir STREQUAL "")
            get_source_file_property(_generated_include_dirs "${_generated_cpp}" ${_gentest_scope} INCLUDE_DIRECTORIES)
            if(_generated_include_dirs STREQUAL "NOTFOUND" OR _generated_include_dirs STREQUAL "")
                set(_generated_include_dirs "${_orig_dir}")
            else()
                list(APPEND _generated_include_dirs "${_orig_dir}")
                list(REMOVE_DUPLICATES _generated_include_dirs)
            endif()
            set_source_files_properties("${_generated_cpp}" ${_gentest_scope}
                PROPERTIES INCLUDE_DIRECTORIES "${_generated_include_dirs}")
        endif()

        if(GENTEST_EXTRA_CPP)
            list(GET GENTEST_EXTRA_CPP ${_idx} _extra_cpp)
            if(NOT _extra_cpp STREQUAL "__gentest_no_registration__")
                foreach(_prop IN LISTS _gentest_source_props)
                    get_source_file_property(_val "${_orig_entry}" ${_gentest_scope} ${_prop})
                    if(_val STREQUAL "NOTFOUND")
                        get_source_file_property(_val "${_orig_abs}" ${_gentest_scope} ${_prop})
                    endif()
                    if(NOT _val STREQUAL "NOTFOUND")
                        set_source_files_properties("${_extra_cpp}" ${_gentest_scope} PROPERTIES ${_prop} "${_val}")
                    endif()
                endforeach()

                if(NOT GENTEST_NO_IMPLICIT_SOURCE_DIR AND NOT _orig_dir STREQUAL "")
                    get_source_file_property(_extra_include_dirs "${_extra_cpp}" ${_gentest_scope} INCLUDE_DIRECTORIES)
                    if(_extra_include_dirs STREQUAL "NOTFOUND" OR _extra_include_dirs STREQUAL "")
                        set(_extra_include_dirs "${_orig_dir}")
                    else()
                        list(APPEND _extra_include_dirs "${_orig_dir}")
                        list(REMOVE_DUPLICATES _extra_include_dirs)
                    endif()
                    set_source_files_properties("${_extra_cpp}" ${_gentest_scope}
                        PROPERTIES INCLUDE_DIRECTORIES "${_extra_include_dirs}")
                endif()
            endif()
        endif()
    endforeach()
endfunction()

function(_gentest_prepare_tu_mode)
    set(one_value_args
        TARGET TARGET_ID OUTPUT_DIR
        OUT_OUTPUT_ROOT OUT_OUTPUT_DIR OUT_WRAPPER_CPP OUT_WRAPPER_HEADERS OUT_EXTRA_CPP
        OUT_ARTIFACT_MANIFEST OUT_COMPILE_CONTEXT_IDS)
    set(multi_value_args TUS TU_SOURCE_ENTRIES MODULE_NAMES NEEDS_MODULE_SCAN)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(GENTEST_OUTPUT_DIR)
        set(_gentest_output_dir "${GENTEST_OUTPUT_DIR}")
    else()
        set(_gentest_output_dir "${CMAKE_CURRENT_BINARY_DIR}/gentest/${GENTEST_TARGET_ID}")
    endif()

    if("${_gentest_output_dir}" MATCHES "\\$<")
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): OUTPUT_DIR contains generator expressions, which is not supported for generated "
            "named-module mock providers (they require a concrete directory for generated module units). "
            "Pass a concrete OUTPUT_DIR.")
    endif()

    _gentest_normalize_path_and_key("${_gentest_output_dir}" "${CMAKE_CURRENT_BINARY_DIR}" _gentest_outdir_abs _gentest_outdir_key)
    set(_gentest_output_root "${_gentest_outdir_abs}")

    _gentest_reserve_unique_owner("GENTEST_CODEGEN_OUTDIR_OWNER" "${_gentest_outdir_key}" "${GENTEST_TARGET}" _gentest_prev_owner)
    if(_gentest_prev_owner AND NOT _gentest_prev_owner STREQUAL "${GENTEST_TARGET}")
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): OUTPUT_DIR '${_gentest_outdir_abs}' is already used by '${_gentest_prev_owner}'. "
            "Each target should have a unique OUTPUT_DIR to avoid generated file clobbering.")
    endif()
    _gentest_configure_output_dir("${_gentest_output_root}" _gentest_output_dir)

    set(_gentest_wrapper_cpp "")
    set(_gentest_wrapper_headers "")
    set(_gentest_registration_cpp "")
    set(_gentest_compile_context_ids "")
    list(LENGTH GENTEST_TUS _gentest_tu_count)
    math(EXPR _gentest_last_tu "${_gentest_tu_count} - 1")
    foreach(_gentest_idx RANGE 0 ${_gentest_last_tu})
        list(GET GENTEST_TUS ${_gentest_idx} _tu)
        list(GET GENTEST_MODULE_NAMES ${_gentest_idx} _module_name)
        get_filename_component(_stem "${_tu}" NAME_WE)
        string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _stem "${_stem}")
        if(_stem STREQUAL "")
            set(_stem "tu")
        endif()
        _gentest_shorten_generated_stem("${_stem}" _stem)
        set(_idx_str "${_gentest_idx}")
        string(LENGTH "${_idx_str}" _idx_len)
        if(_idx_len LESS 4)
            math(EXPR _pad "4 - ${_idx_len}")
            string(REPEAT "0" ${_pad} _zeros)
            set(_idx_str "${_zeros}${_idx_str}")
        endif()
        list(APPEND _gentest_wrapper_headers "${_gentest_output_dir}/tu_${_idx_str}_${_stem}.gentest.h")
        if(_module_name STREQUAL "__gentest_no_module__")
            list(APPEND _gentest_wrapper_cpp "${_gentest_output_dir}/tu_${_idx_str}_${_stem}.gentest.cpp")
            list(APPEND _gentest_registration_cpp "__gentest_no_registration__")
        else()
            _gentest_make_module_wrapper_output_path("${_gentest_output_dir}" "${_tu}" ${_gentest_idx} _gentest_module_wrap_cpp)
            list(APPEND _gentest_wrapper_cpp "${_gentest_module_wrap_cpp}")
            list(APPEND _gentest_registration_cpp "__gentest_no_registration__")
        endif()
        list(APPEND _gentest_compile_context_ids "${GENTEST_TARGET_ID}:${_tu}")
    endforeach()

    file(MAKE_DIRECTORY "${_gentest_output_root}")

    set(_gentest_module_generated_sources "")
    set(_gentest_extra_cpp "")
    list(LENGTH _gentest_wrapper_cpp _gentest_wrapper_count)
    math(EXPR _gentest_last "${_gentest_wrapper_count} - 1")
    foreach(_idx RANGE 0 ${_gentest_last})
        list(GET GENTEST_TUS ${_idx} _orig_abs)
        list(GET _gentest_wrapper_cpp ${_idx} _wrap_cpp)
        list(GET _gentest_wrapper_headers ${_idx} _wrap_header)
        list(GET _gentest_registration_cpp ${_idx} _reg_cpp)
        list(GET GENTEST_MODULE_NAMES ${_idx} _module_name)
        list(GET GENTEST_NEEDS_MODULE_SCAN ${_idx} _needs_module_scan)
        get_filename_component(_wrap_header_name "${_wrap_header}" NAME)

        if(_module_name STREQUAL "__gentest_no_module__")
            file(RELATIVE_PATH _rel_src "${_gentest_output_dir}" "${_orig_abs}")
            string(REPLACE "\\" "/" _rel_src "${_rel_src}")

            set(_gentest_shim_preamble "")
            set(_gentest_registration_guard_begin "")
            set(_gentest_registration_guard_end "")
            if(_needs_module_scan)
                set(_gentest_shim_preamble
"// Keep registration support declarations before any import in the owner TU.
// GCC rejects standard-library/runtime declarations from headers after importing
// the same declarations from a named module.
#include <array>
#include <chrono>
#include <fmt/format.h>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>

#include \"gentest/async.h\"
#include \"gentest/detail/generated_runtime.h\"

#if !defined(GENTEST_CASE_API_VERSION) || GENTEST_CASE_API_VERSION < 7 || \\
    !defined(GENTEST_CASE_API_HAS_OWNER) || !GENTEST_CASE_API_HAS_OWNER
#error \"gentest_codegen output requires gentest headers with Case::is_death; use matching gentest headers/runtime\"
#endif
#if !defined(GENTEST_BENCHMARK_API_VERSION) || GENTEST_BENCHMARK_API_VERSION < 1
#error \"gentest_codegen output requires benchmark API version 1; use matching gentest headers/runtime\"
#endif

")
                set(_gentest_registration_guard_begin "#define GENTEST_TU_REGISTRATION_HEADER_NO_PREAMBLE 1\n")
                set(_gentest_registration_guard_end "#undef GENTEST_TU_REGISTRATION_HEADER_NO_PREAMBLE\n")
            endif()

            set(_shim_content
"// This file is auto-generated by gentest (CMake shim).\n\
// Do not edit manually.\n\
\n\
${_gentest_shim_preamble}\
// Include the original translation unit so fixture types and test bodies are\n\
// visible for wrappers.\n\
// NOLINTNEXTLINE(bugprone-suspicious-include)\n\
#include \"${_rel_src}\"\n\
\n\
// Include generated registrations after the original TU is visible.\n\
// During codegen or module-dependency scans, this header may not exist yet.\n\
#if !defined(GENTEST_CODEGEN) && __has_include(\"${_wrap_header_name}\")\n\
${_gentest_registration_guard_begin}\
#include \"${_wrap_header_name}\"\n\
${_gentest_registration_guard_end}\
#endif\n")

            file(GENERATE OUTPUT "${_wrap_cpp}" CONTENT "${_shim_content}")
            if(_needs_module_scan)
                set_source_files_properties("${_wrap_cpp}" PROPERTIES OBJECT_DEPENDS "${_wrap_header}" CXX_SCAN_FOR_MODULES ON)
            else()
                set_source_files_properties("${_wrap_cpp}" PROPERTIES OBJECT_DEPENDS "${_wrap_header}" CXX_SCAN_FOR_MODULES OFF)
            endif()
        else()
            set_source_files_properties("${_wrap_cpp}" PROPERTIES OBJECT_DEPENDS "${_wrap_header}")
            list(APPEND _gentest_module_generated_sources "${_wrap_cpp}")
        endif()
    endforeach()

    set_source_files_properties(${_gentest_wrapper_cpp} PROPERTIES GENERATED TRUE SKIP_LINTING ON SKIP_UNITY_BUILD_INCLUSION ON)
    if(_gentest_extra_cpp)
        set_source_files_properties(${_gentest_extra_cpp} PROPERTIES GENERATED TRUE SKIP_LINTING ON SKIP_UNITY_BUILD_INCLUSION ON)
    endif()
    set_source_files_properties(${_gentest_wrapper_headers} PROPERTIES GENERATED TRUE)
    if(_gentest_module_generated_sources)
        set_source_files_properties(${_gentest_module_generated_sources} PROPERTIES CXX_SCAN_FOR_MODULES ON)
    endif()
    # Apply original source properties after wrapper defaults so explicit
    # per-source scan overrides are preserved for generated wrappers.
    _gentest_copy_source_properties_to_generated_sources(
        TARGET ${GENTEST_TARGET}
        TU_SOURCE_ENTRIES ${GENTEST_TU_SOURCE_ENTRIES}
        TUS ${GENTEST_TUS}
        GENERATED_SOURCES ${_gentest_wrapper_cpp}
        EXTRA_CPP ${_gentest_registration_cpp})

    set(${GENTEST_OUT_OUTPUT_ROOT} "${_gentest_output_root}" PARENT_SCOPE)
    set(${GENTEST_OUT_OUTPUT_DIR} "${_gentest_output_dir}" PARENT_SCOPE)
    set(${GENTEST_OUT_WRAPPER_CPP} "${_gentest_wrapper_cpp}" PARENT_SCOPE)
    set(${GENTEST_OUT_WRAPPER_HEADERS} "${_gentest_wrapper_headers}" PARENT_SCOPE)
    set(${GENTEST_OUT_EXTRA_CPP} "${_gentest_extra_cpp}" PARENT_SCOPE)
    set(${GENTEST_OUT_ARTIFACT_MANIFEST} "${_gentest_output_dir}/${GENTEST_TARGET_ID}.artifact_manifest.json" PARENT_SCOPE)
    set(${GENTEST_OUT_COMPILE_CONTEXT_IDS} "${_gentest_compile_context_ids}" PARENT_SCOPE)
endfunction()

function(_gentest_prepare_header_declaration_mode)
    set(one_value_args
        TARGET TARGET_ID OUTPUT_DIR OUT_OUTPUT_ROOT OUT_OUTPUT_DIR OUT_REGISTRATION_CPP OUT_MANIFEST OUT_COMPILE_CONTEXT_IDS)
    set(multi_value_args TUS TU_SOURCE_ENTRIES)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(GENTEST_OUTPUT_DIR)
        set(_gentest_output_dir "${GENTEST_OUTPUT_DIR}")
    else()
        set(_gentest_output_dir "${CMAKE_CURRENT_BINARY_DIR}/gentest/${GENTEST_TARGET_ID}")
    endif()
    if("${_gentest_output_dir}" MATCHES "\\$<")
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): OUTPUT_DIR contains generator expressions, which is not supported by "
            "header registration. Pass a concrete OUTPUT_DIR.")
    endif()

    _gentest_normalize_path_and_key("${_gentest_output_dir}" "${CMAKE_CURRENT_BINARY_DIR}" _gentest_outdir_abs _gentest_outdir_key)
    set(_gentest_output_root "${_gentest_outdir_abs}")
    _gentest_reserve_unique_owner("GENTEST_CODEGEN_OUTDIR_OWNER" "${_gentest_outdir_key}" "${GENTEST_TARGET}" _gentest_prev_owner)
    if(_gentest_prev_owner AND NOT _gentest_prev_owner STREQUAL "${GENTEST_TARGET}")
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): OUTPUT_DIR '${_gentest_outdir_abs}' is already used by '${_gentest_prev_owner}'. "
            "Each target should have a unique OUTPUT_DIR to avoid generated file clobbering.")
    endif()
    _gentest_configure_output_dir("${_gentest_output_root}" _gentest_output_dir)

    set(_gentest_explicit_cxx "")
    set(_gentest_registration_cpp "")
    set(_gentest_compile_context_ids "")
    list(LENGTH GENTEST_TUS _gentest_tu_count)
    if(_gentest_tu_count EQUAL 0)
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): provide at least one source file or header to scan.")
    endif()
    math(EXPR _gentest_last_tu "${_gentest_tu_count} - 1")
    foreach(_gentest_idx RANGE 0 ${_gentest_last_tu})
        list(GET GENTEST_TUS ${_gentest_idx} _gentest_tu)
        get_filename_component(_gentest_stem "${_gentest_tu}" NAME_WE)
        string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _gentest_stem "${_gentest_stem}")
        if(_gentest_stem STREQUAL "")
            set(_gentest_stem "tu")
        endif()
        _gentest_shorten_generated_stem("${_gentest_stem}" _gentest_stem)
        set(_gentest_idx_str "${_gentest_idx}")
        string(LENGTH "${_gentest_idx_str}" _gentest_idx_len)
        if(_gentest_idx_len LESS 4)
            math(EXPR _gentest_pad "4 - ${_gentest_idx_len}")
            string(REPEAT "0" ${_gentest_pad} _gentest_zeros)
            set(_gentest_idx_str "${_gentest_zeros}${_gentest_idx_str}")
        endif()
        set(_gentest_registration "${_gentest_output_dir}/tu_${_gentest_idx_str}_${_gentest_stem}.header_registration.gentest.cpp")
        list(APPEND _gentest_registration_cpp "${_gentest_registration}")
        list(APPEND _gentest_compile_context_ids "${GENTEST_TARGET_ID}:${_gentest_tu}")

        # Codegen retargets the registration command to the original input.
        # Keep the C++ driver flag when its extension cannot imply the language.
        get_source_file_property(_language "${_gentest_tu}" TARGET_DIRECTORY ${GENTEST_TARGET} LANGUAGE)
        get_filename_component(_extension "${_gentest_tu}" LAST_EXT)
        string(REGEX REPLACE "^[.]" "" _suffix "${_extension}")
        if(_language STREQUAL "CXX" AND NOT _suffix IN_LIST CMAKE_CXX_SOURCE_FILE_EXTENSIONS)
            list(APPEND _gentest_explicit_cxx "${_gentest_registration}")
        endif()
    endforeach()

    # CMake looks up source properties by concrete path. A literal $<CONFIG>
    # would drop the language, definitions and flags from the scan command.
    set(_configs "${CMAKE_CONFIGURATION_TYPES}")
    if(NOT _configs)
        set(_configs ".")
    endif()
    foreach(_config IN LISTS _configs)
        string(REPLACE "$<CONFIG>" "${_config}" _sources "${_gentest_registration_cpp}")
        if(_gentest_explicit_cxx)
            string(REPLACE "$<CONFIG>" "${_config}" _explicit_cxx "${_gentest_explicit_cxx}")
            set_source_files_properties(${_explicit_cxx} TARGET_DIRECTORY ${GENTEST_TARGET} PROPERTIES LANGUAGE CXX)
        endif()
        _gentest_copy_source_properties_to_generated_sources(
            NO_IMPLICIT_SOURCE_DIR
            TARGET ${GENTEST_TARGET}
            TU_SOURCE_ENTRIES ${GENTEST_TU_SOURCE_ENTRIES}
            TUS ${GENTEST_TUS}
            GENERATED_SOURCES ${_sources})
        # Keep module scanning disabled after copying the authored properties.
        set_source_files_properties(${_sources} TARGET_DIRECTORY ${GENTEST_TARGET} PROPERTIES
            GENERATED TRUE
            SKIP_LINTING ON
            SKIP_UNITY_BUILD_INCLUSION ON
            CXX_SCAN_FOR_MODULES OFF)
    endforeach()

    set(${GENTEST_OUT_OUTPUT_ROOT} "${_gentest_output_root}" PARENT_SCOPE)
    set(${GENTEST_OUT_OUTPUT_DIR} "${_gentest_output_dir}" PARENT_SCOPE)
    set(${GENTEST_OUT_REGISTRATION_CPP} "${_gentest_registration_cpp}" PARENT_SCOPE)
    set(${GENTEST_OUT_MANIFEST} "${_gentest_output_dir}/${GENTEST_TARGET_ID}.artifact_manifest.json" PARENT_SCOPE)
    set(${GENTEST_OUT_COMPILE_CONTEXT_IDS} "${_gentest_compile_context_ids}" PARENT_SCOPE)
endfunction()

function(_gentest_prepare_module_registration_mode)
    set(one_value_args
        TARGET TARGET_ID OUTPUT_DIR OUT_OUTPUT_ROOT OUT_OUTPUT_DIR
        OUT_REGISTRATION_CPP OUT_WRAPPER_HEADERS OUT_MANIFEST OUT_COMPILE_CONTEXT_IDS)
    set(multi_value_args TUS TU_SOURCE_ENTRIES NEEDS_MODULE_SCAN)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(GENTEST_OUTPUT_DIR)
        set(_gentest_output_dir "${GENTEST_OUTPUT_DIR}")
    else()
        set(_gentest_output_dir "${CMAKE_CURRENT_BINARY_DIR}/gentest/${GENTEST_TARGET_ID}")
    endif()

    if("${_gentest_output_dir}" MATCHES "\\$<")
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): OUTPUT_DIR contains generator expressions, which is not supported in "
            "MODULE_REGISTRATION mode. Pass a concrete OUTPUT_DIR.")
    endif()

    _gentest_normalize_path_and_key("${_gentest_output_dir}" "${CMAKE_CURRENT_BINARY_DIR}" _gentest_outdir_abs _gentest_outdir_key)
    set(_gentest_output_root "${_gentest_outdir_abs}")

    _gentest_reserve_unique_owner("GENTEST_CODEGEN_OUTDIR_OWNER" "${_gentest_outdir_key}" "${GENTEST_TARGET}" _gentest_prev_owner)
    if(_gentest_prev_owner AND NOT _gentest_prev_owner STREQUAL "${GENTEST_TARGET}")
        message(FATAL_ERROR
            "gentest_attach_codegen(${GENTEST_TARGET}): OUTPUT_DIR '${_gentest_outdir_abs}' is already used by '${_gentest_prev_owner}'. "
            "Each target should have a unique OUTPUT_DIR to avoid generated file clobbering.")
    endif()
    _gentest_configure_output_dir("${_gentest_output_root}" _gentest_output_dir)

    set(_gentest_wrapper_headers "")
    set(_gentest_registration_cpp "")
    set(_gentest_compile_context_ids "")
    list(LENGTH GENTEST_TUS _gentest_tu_count)
    math(EXPR _gentest_last_tu "${_gentest_tu_count} - 1")
    foreach(_gentest_idx RANGE 0 ${_gentest_last_tu})
        list(GET GENTEST_TUS ${_gentest_idx} _tu)
        get_filename_component(_stem "${_tu}" NAME_WE)
        string(REGEX REPLACE "[^A-Za-z0-9_]" "_" _stem "${_stem}")
        if(_stem STREQUAL "")
            set(_stem "tu")
        endif()
        _gentest_shorten_generated_stem("${_stem}" _stem)
        set(_idx_str "${_gentest_idx}")
        string(LENGTH "${_idx_str}" _idx_len)
        if(_idx_len LESS 4)
            math(EXPR _pad "4 - ${_idx_len}")
            string(REPEAT "0" ${_pad} _zeros)
            set(_idx_str "${_zeros}${_idx_str}")
        endif()
        list(APPEND _gentest_wrapper_headers "${_gentest_output_dir}/tu_${_idx_str}_${_stem}.gentest.h")
        _gentest_make_module_registration_output_path("${_gentest_output_dir}" "${_tu}" ${_gentest_idx} _gentest_reg_cpp)
        list(APPEND _gentest_registration_cpp "${_gentest_reg_cpp}")
        list(APPEND _gentest_compile_context_ids "${GENTEST_TARGET_ID}:${_tu}")
    endforeach()

    file(MAKE_DIRECTORY "${_gentest_output_root}")

    set_source_files_properties(${_gentest_registration_cpp} TARGET_DIRECTORY ${GENTEST_TARGET} PROPERTIES
        GENERATED TRUE
        SKIP_LINTING ON
        SKIP_UNITY_BUILD_INCLUSION ON
        CXX_SCAN_FOR_MODULES ON)
    set_source_files_properties(${_gentest_wrapper_headers} PROPERTIES GENERATED TRUE)
    _gentest_copy_source_properties_to_generated_sources(
        TARGET ${GENTEST_TARGET}
        TU_SOURCE_ENTRIES ${GENTEST_TU_SOURCE_ENTRIES}
        TUS ${GENTEST_TUS}
        GENERATED_SOURCES ${_gentest_registration_cpp})
    set_source_files_properties(${_gentest_registration_cpp} TARGET_DIRECTORY ${GENTEST_TARGET}
        PROPERTIES CXX_SCAN_FOR_MODULES ON)

    set(${GENTEST_OUT_OUTPUT_ROOT} "${_gentest_output_root}" PARENT_SCOPE)
    set(${GENTEST_OUT_OUTPUT_DIR} "${_gentest_output_dir}" PARENT_SCOPE)
    set(${GENTEST_OUT_REGISTRATION_CPP} "${_gentest_registration_cpp}" PARENT_SCOPE)
    set(${GENTEST_OUT_WRAPPER_HEADERS} "${_gentest_wrapper_headers}" PARENT_SCOPE)
    set(${GENTEST_OUT_MANIFEST} "${_gentest_output_dir}/${GENTEST_TARGET_ID}.artifact_manifest.json" PARENT_SCOPE)
    set(${GENTEST_OUT_COMPILE_CONTEXT_IDS} "${_gentest_compile_context_ids}" PARENT_SCOPE)
endfunction()

function(_gentest_append_artifact_manifest_validation_values args_var option)
    set(_gentest_args "${${args_var}}")
    foreach(_gentest_value IN LISTS ARGN)
        list(APPEND _gentest_args "${option}" "${_gentest_value}")
    endforeach()
    set(${args_var} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_make_artifact_manifest_validation_args)
    set(one_value_args
        MANIFEST STAMP INCLUDE_DIR DEPFILE TARGET_ATTACHMENT ARTIFACT_ROLE COMPILE_AS REQUIRES_MODULE_SCAN
        INCLUDES_AUTHORED_SOURCE REPLACES_AUTHORED_SOURCE COMPDB OUT_ARGS)
    set(multi_value_args
        SOURCES SOURCE_KINDS REGISTRATION_OUTPUTS HEADERS COMPILE_CONTEXT_IDS SOURCE_REGISTRATION_OUTPUTS
        SCAN_SLOT_KINDS)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    set(_gentest_args
        validate-artifact-manifest
        --manifest "${GENTEST_MANIFEST}"
        --stamp "${GENTEST_STAMP}"
        --expected-include-dir "${GENTEST_INCLUDE_DIR}"
        --expected-depfile "${GENTEST_DEPFILE}"
        --expected-target-attachment "${GENTEST_TARGET_ATTACHMENT}"
        --expected-artifact-role "${GENTEST_ARTIFACT_ROLE}"
        --expected-compile-as "${GENTEST_COMPILE_AS}"
        --expected-requires-module-scan "${GENTEST_REQUIRES_MODULE_SCAN}")
    if(GENTEST_COMPDB)
        list(APPEND _gentest_args --compdb "${GENTEST_COMPDB}")
    endif()
    if(DEFINED GENTEST_INCLUDES_AUTHORED_SOURCE)
        list(APPEND _gentest_args --expected-includes-authored-source "${GENTEST_INCLUDES_AUTHORED_SOURCE}")
    endif()
    if(DEFINED GENTEST_REPLACES_AUTHORED_SOURCE)
        list(APPEND _gentest_args --expected-replaces-authored-source "${GENTEST_REPLACES_AUTHORED_SOURCE}")
    endif()
    _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-source" ${GENTEST_SOURCES})
    _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-source-kind" ${GENTEST_SOURCE_KINDS})
    _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-registration-output" ${GENTEST_REGISTRATION_OUTPUTS})
    _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-header" ${GENTEST_HEADERS})
    _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-compile-context-id" ${GENTEST_COMPILE_CONTEXT_IDS})
    if(GENTEST_SCAN_SLOT_KINDS)
        _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-scan-slot-kind" ${GENTEST_SCAN_SLOT_KINDS})
    endif()
    if(GENTEST_SOURCE_REGISTRATION_OUTPUTS)
        _gentest_append_artifact_manifest_validation_values(_gentest_args "--expected-source-registration-output"
            ${GENTEST_SOURCE_REGISTRATION_OUTPUTS})
    endif()
    set(${GENTEST_OUT_ARGS} "${_gentest_args}" PARENT_SCOPE)
endfunction()

function(_gentest_add_artifact_manifest_validation_command)
    set(one_value_args STAMP COMMENT)
    set(multi_value_args COMMAND_LAUNCHER VALIDATION_ARGS DEPENDS)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    # Codegen runs on the host; its response tokenizer follows the host OS.
    if(CMAKE_HOST_WIN32)
        set(_gentest_rsp_content "")
        foreach(_gentest_arg IN LISTS GENTEST_VALIDATION_ARGS)
            # Windows response-file quoting: double backslashes before quotes
            # and before the closing quote, preserving all other backslashes.
            string(REGEX REPLACE "(\\\\*)\"" "\\1\\1\\\\\"" _gentest_arg "${_gentest_arg}")
            string(REGEX REPLACE "(\\\\+)$" "\\1\\1" _gentest_arg "${_gentest_arg}")
            string(APPEND _gentest_rsp_content "\"${_gentest_arg}\"\n")
        endforeach()
        set(_gentest_rsp "${GENTEST_STAMP}.$<CONFIG>.rsp")
        file(GENERATE OUTPUT "${_gentest_rsp}" CONTENT "${_gentest_rsp_content}")
        set(GENTEST_VALIDATION_ARGS "@${_gentest_rsp}")
        list(APPEND GENTEST_DEPENDS "${_gentest_rsp}")
    endif()

    add_custom_command(
        OUTPUT "${GENTEST_STAMP}"
        COMMAND ${GENTEST_COMMAND_LAUNCHER} ${GENTEST_VALIDATION_ARGS}
        COMMAND_EXPAND_LISTS
        DEPENDS ${GENTEST_DEPENDS}
        COMMENT "${GENTEST_COMMENT}"
        VERBATIM)
endfunction()

# Writes codegen arguments, which may be generator expressions that expand to
# lists, to a response file with one quoted argument per line.
function(_gentest_generate_codegen_response_file target response_file)
    # A property accepts expressions whose text contains commas.
    set_property(TARGET ${target} PROPERTY GENTEST_CODEGEN_ARGUMENTS "${ARGN}")
    set(_gentest_args "$<GENEX_EVAL:$<TARGET_PROPERTY:${target},GENTEST_CODEGEN_ARGUMENTS>>")
    set(_gentest_args "$<LIST:FILTER,${_gentest_args},EXCLUDE,^$>")
    if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Windows")
        # Double the backslashes before a quote and before the closing quote.
        set(_gentest_args "$<LIST:TRANSFORM,${_gentest_args},REPLACE,(\\\\*)\",\\1\\1\\\\\">")
        set(_gentest_args "$<LIST:TRANSFORM,${_gentest_args},REPLACE,(\\\\+)$,\\1\\1>")
    else()
        set(_gentest_args "$<LIST:TRANSFORM,${_gentest_args},REPLACE,([\\\"]),\\\\\\1>")
    endif()
    file(GENERATE OUTPUT "${response_file}" CONTENT "\"$<JOIN:${_gentest_args},\"\n\">\"\n")
endfunction()

function(_gentest_attach_tu_wrapper_sources)
    set(one_value_args TARGET TARGET_ID)
    set(multi_value_args REPLACED_TUS REPLACED_SOURCE_ENTRIES WRAPPER_CPP MODULE_NAMES EXTRA_CPP CODEGEN_OUTPUTS)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    get_target_property(_gentest_target_sources ${GENTEST_TARGET} SOURCES)
    if(NOT _gentest_target_sources)
        set(_gentest_target_sources "")
    endif()

    set(_gentest_wrap_keys "")
    set(_gentest_module_source_entries "")
    set(_gentest_module_tus "")
    set(_gentest_module_wrappers "")
    set(_gentest_nonmodule_wrappers "")
    list(LENGTH GENTEST_REPLACED_TUS _gentest_replaced_count)
    math(EXPR _gentest_last_replaced "${_gentest_replaced_count} - 1")
    foreach(_idx RANGE 0 ${_gentest_last_replaced})
        list(GET GENTEST_REPLACED_TUS ${_idx} _tu)
        list(GET GENTEST_REPLACED_SOURCE_ENTRIES ${_idx} _src_entry)
        list(GET GENTEST_WRAPPER_CPP ${_idx} _wrap_cpp)
        list(GET GENTEST_MODULE_NAMES ${_idx} _module_name)
        _gentest_normalize_path_and_key("${_tu}" "${CMAKE_CURRENT_SOURCE_DIR}" _abs _key)
        list(APPEND _gentest_wrap_keys "${_key}")
        if(_module_name STREQUAL "__gentest_no_module__")
            list(APPEND _gentest_nonmodule_wrappers "${_wrap_cpp}")
        else()
            list(APPEND _gentest_module_source_entries "${_src_entry}")
            list(APPEND _gentest_module_tus "${_tu}")
            list(APPEND _gentest_module_wrappers "${_wrap_cpp}")
        endif()
    endforeach()

    set(_gentest_new_sources "")
    foreach(_src IN LISTS _gentest_target_sources)
        if("${_src}" MATCHES "\\$<")
            list(APPEND _gentest_new_sources "${_src}")
            continue()
        endif()
        list(FIND GENTEST_REPLACED_SOURCE_ENTRIES "${_src}" _src_entry_idx)
        if(NOT _src_entry_idx EQUAL -1)
            continue()
        endif()
        _gentest_normalize_path_and_key("${_src}" "${CMAKE_CURRENT_SOURCE_DIR}" _abs _key)
        list(FIND _gentest_wrap_keys "${_key}" _found)
        if(_found EQUAL -1)
            list(APPEND _gentest_new_sources "${_src}")
        endif()
    endforeach()

    if(_gentest_nonmodule_wrappers)
        list(APPEND _gentest_new_sources ${_gentest_nonmodule_wrappers})
    endif()
    set_property(TARGET ${GENTEST_TARGET} PROPERTY GENTEST_CODEGEN_NONMODULE_WRAPPERS "${_gentest_nonmodule_wrappers}")
    if(GENTEST_EXTRA_CPP)
        list(APPEND _gentest_new_sources ${GENTEST_EXTRA_CPP})
    endif()

    get_target_property(_gentest_module_sets ${GENTEST_TARGET} CXX_MODULE_SETS)
    set(_gentest_module_keys_in_sets "")
    if(NOT _gentest_module_sets STREQUAL "NOTFOUND")
        foreach(_gentest_module_set IN LISTS _gentest_module_sets)
            get_target_property(_gentest_module_files ${GENTEST_TARGET} CXX_MODULE_SET_${_gentest_module_set})
            if(_gentest_module_files STREQUAL "NOTFOUND")
                continue()
            endif()
            get_target_property(_gentest_module_dirs ${GENTEST_TARGET} CXX_MODULE_DIRS_${_gentest_module_set})
            if(_gentest_module_dirs STREQUAL "NOTFOUND")
                set(_gentest_module_dirs "")
            endif()
            set(_gentest_new_module_files "")
            foreach(_gentest_module_file IN LISTS _gentest_module_files)
                if("${_gentest_module_file}" MATCHES "\\$<")
                    list(APPEND _gentest_new_module_files "${_gentest_module_file}")
                    continue()
                endif()

                set(_gentest_replaced FALSE)
                list(LENGTH _gentest_module_wrappers _gentest_module_wrapper_count)
                if(_gentest_module_wrapper_count GREATER 0)
                    math(EXPR _gentest_last_module_wrapper "${_gentest_module_wrapper_count} - 1")
                    foreach(_idx RANGE 0 ${_gentest_last_module_wrapper})
                        list(GET _gentest_module_source_entries ${_idx} _module_src_entry)
                        list(GET _gentest_module_tus ${_idx} _module_tu)
                        list(GET _gentest_module_wrappers ${_idx} _module_wrap_cpp)
                        if(_gentest_module_file STREQUAL "${_module_src_entry}")
                            list(APPEND _gentest_new_module_files "${_module_wrap_cpp}")
                            _gentest_normalize_path_and_key("${_module_tu}" "${CMAKE_CURRENT_SOURCE_DIR}" _abs _key)
                            list(APPEND _gentest_module_keys_in_sets "${_key}")
                            set(_gentest_replaced TRUE)
                            break()
                        endif()
                        _gentest_normalize_path_and_key("${_gentest_module_file}" "${CMAKE_CURRENT_SOURCE_DIR}" _module_file_abs _module_file_key)
                        _gentest_normalize_path_and_key("${_module_tu}" "${CMAKE_CURRENT_SOURCE_DIR}" _module_tu_abs _module_tu_key)
                        if(_module_file_key STREQUAL _module_tu_key)
                            list(APPEND _gentest_new_module_files "${_module_wrap_cpp}")
                            list(APPEND _gentest_module_keys_in_sets "${_module_tu_key}")
                            set(_gentest_replaced TRUE)
                            break()
                        endif()
                    endforeach()
                endif()

                if(NOT _gentest_replaced)
                    list(APPEND _gentest_new_module_files "${_gentest_module_file}")
                endif()
            endforeach()

            set_property(TARGET ${GENTEST_TARGET} PROPERTY CXX_MODULE_SET_${_gentest_module_set} "${_gentest_new_module_files}")
            # Drop base directories that no longer hold any file of the set. When
            # every unit was replaced by its wrapper, the authored base (often the
            # source directory) would otherwise contain the wrapper directory of a
            # build tree inside it, and CMake rejects nested base directories.
            set(_gentest_remaining_module_files "")
            set(_gentest_module_set_has_genex FALSE)
            foreach(_gentest_module_file IN LISTS _gentest_new_module_files)
                # Known wrappers may contain $<CONFIG>; they do not need an
                # authored base directory even when their path is unevaluated.
                if(_gentest_module_file IN_LIST _gentest_module_wrappers)
                    continue()
                elseif("${_gentest_module_file}" MATCHES "\\$<")
                    set(_gentest_module_set_has_genex TRUE)
                else()
                    list(APPEND _gentest_remaining_module_files "${_gentest_module_file}")
                endif()
            endforeach()
            if(NOT _gentest_module_set_has_genex)
                set(_gentest_kept_module_dirs "")
                foreach(_gentest_module_dir IN LISTS _gentest_module_dirs)
                    if("${_gentest_module_dir}" MATCHES "\\$<")
                        list(APPEND _gentest_kept_module_dirs "${_gentest_module_dir}")
                        continue()
                    endif()
                    get_filename_component(_gentest_module_dir_abs "${_gentest_module_dir}" ABSOLUTE
                        BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                    foreach(_gentest_remaining_file IN LISTS _gentest_remaining_module_files)
                        get_filename_component(_gentest_remaining_abs "${_gentest_remaining_file}" ABSOLUTE
                            BASE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
                        cmake_path(IS_PREFIX _gentest_module_dir_abs "${_gentest_remaining_abs}" NORMALIZE
                            _gentest_dir_holds_file)
                        if(_gentest_dir_holds_file)
                            list(APPEND _gentest_kept_module_dirs "${_gentest_module_dir}")
                            break()
                        endif()
                    endforeach()
                endforeach()
                set(_gentest_module_dirs "${_gentest_kept_module_dirs}")
            endif()
            foreach(_gentest_module_wrapper IN LISTS _gentest_module_wrappers)
                get_filename_component(_gentest_module_wrapper_dir "${_gentest_module_wrapper}" DIRECTORY)
                list(APPEND _gentest_module_dirs "${_gentest_module_wrapper_dir}")
            endforeach()
            list(REMOVE_DUPLICATES _gentest_module_dirs)
            set_property(TARGET ${GENTEST_TARGET} PROPERTY CXX_MODULE_DIRS_${_gentest_module_set} "${_gentest_module_dirs}")
        endforeach()
    endif()

    if(_gentest_module_wrappers)
        set(_gentest_generated_module_wrappers "")
        list(LENGTH _gentest_module_wrappers _gentest_module_wrapper_count)
        math(EXPR _gentest_last_module_wrapper "${_gentest_module_wrapper_count} - 1")
        foreach(_idx RANGE 0 ${_gentest_last_module_wrapper})
            list(GET _gentest_module_tus ${_idx} _module_tu)
            list(GET _gentest_module_wrappers ${_idx} _module_wrap_cpp)
            _gentest_normalize_path_and_key("${_module_tu}" "${CMAKE_CURRENT_SOURCE_DIR}" _module_tu_abs _module_tu_key)
            list(FIND _gentest_module_keys_in_sets "${_module_tu_key}" _module_in_set_idx)
            if(_module_in_set_idx EQUAL -1)
                list(APPEND _gentest_generated_module_wrappers "${_module_wrap_cpp}")
            endif()
        endforeach()
        if(_gentest_generated_module_wrappers)
            set(_gentest_generated_module_dirs "")
            foreach(_gentest_module_wrapper IN LISTS _gentest_generated_module_wrappers)
                get_filename_component(_gentest_module_wrapper_dir "${_gentest_module_wrapper}" DIRECTORY)
                list(APPEND _gentest_generated_module_dirs "${_gentest_module_wrapper_dir}")
            endforeach()
            list(REMOVE_DUPLICATES _gentest_generated_module_dirs)
            target_sources(${GENTEST_TARGET}
                PRIVATE
                    FILE_SET gentest_codegen_modules_${GENTEST_TARGET_ID}
                    TYPE CXX_MODULES
                    BASE_DIRS ${_gentest_generated_module_dirs}
                    FILES ${_gentest_generated_module_wrappers})
        endif()
    endif()

    set_property(TARGET ${GENTEST_TARGET} PROPERTY SOURCES "${_gentest_new_sources}")

    add_custom_target(gentest_codegen_${GENTEST_TARGET_ID} DEPENDS ${GENTEST_CODEGEN_OUTPUTS})
    set_property(TARGET ${GENTEST_TARGET} PROPERTY GENTEST_CODEGEN_DEP_TARGET gentest_codegen_${GENTEST_TARGET_ID})
    if(TARGET gentest_codegen_all)
        add_dependencies(gentest_codegen_all gentest_codegen_${GENTEST_TARGET_ID})
    endif()
    add_dependencies(${GENTEST_TARGET} gentest_codegen_${GENTEST_TARGET_ID})
endfunction()

function(_gentest_attach_module_registration_sources)
    set(one_value_args TARGET TARGET_ID)
    set(multi_value_args REGISTRATION_CPP CODEGEN_OUTPUTS)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(GENTEST_REGISTRATION_CPP)
        target_sources(${GENTEST_TARGET} PRIVATE ${GENTEST_REGISTRATION_CPP})
        set_source_files_properties(${GENTEST_REGISTRATION_CPP} TARGET_DIRECTORY ${GENTEST_TARGET}
            PROPERTIES GENERATED TRUE SKIP_LINTING ON SKIP_UNITY_BUILD_INCLUSION ON CXX_SCAN_FOR_MODULES ON)
    endif()

    add_custom_target(gentest_codegen_${GENTEST_TARGET_ID} DEPENDS ${GENTEST_CODEGEN_OUTPUTS})
    set_property(TARGET ${GENTEST_TARGET} PROPERTY GENTEST_CODEGEN_DEP_TARGET gentest_codegen_${GENTEST_TARGET_ID})
    if(TARGET gentest_codegen_all)
        add_dependencies(gentest_codegen_all gentest_codegen_${GENTEST_TARGET_ID})
    endif()
    add_dependencies(${GENTEST_TARGET} gentest_codegen_${GENTEST_TARGET_ID})
endfunction()

function(_gentest_attach_header_declaration_registration_sources)
    set(one_value_args TARGET TARGET_ID)
    set(multi_value_args REGISTRATION_CPP CODEGEN_OUTPUTS)
    cmake_parse_arguments(GENTEST "" "${one_value_args}" "${multi_value_args}" ${ARGN})

    if(GENTEST_REGISTRATION_CPP)
        target_sources(${GENTEST_TARGET} PRIVATE ${GENTEST_REGISTRATION_CPP})
        set_source_files_properties(${GENTEST_REGISTRATION_CPP} TARGET_DIRECTORY ${GENTEST_TARGET}
            PROPERTIES GENERATED TRUE SKIP_LINTING ON SKIP_UNITY_BUILD_INCLUSION ON CXX_SCAN_FOR_MODULES OFF)
    endif()

    add_custom_target(gentest_codegen_${GENTEST_TARGET_ID} DEPENDS ${GENTEST_CODEGEN_OUTPUTS})
    set_property(TARGET ${GENTEST_TARGET} PROPERTY GENTEST_CODEGEN_DEP_TARGET gentest_codegen_${GENTEST_TARGET_ID})
    if(TARGET gentest_codegen_all)
        add_dependencies(gentest_codegen_all gentest_codegen_${GENTEST_TARGET_ID})
    endif()
    add_dependencies(${GENTEST_TARGET} gentest_codegen_${GENTEST_TARGET_ID})
endfunction()


function(_gentest_enable_nonmodule_wrapper_scanning target)
    get_target_property(_gentest_nonmodule_wrappers "${target}" GENTEST_CODEGEN_NONMODULE_WRAPPERS)
    if(_gentest_nonmodule_wrappers AND NOT _gentest_nonmodule_wrappers MATCHES "-NOTFOUND$")
        set_source_files_properties(${_gentest_nonmodule_wrappers} TARGET_DIRECTORY ${target} PROPERTIES CXX_SCAN_FOR_MODULES ON)
    endif()
endfunction()

# gentest_link_mocks(<target> [PRIVATE|PUBLIC|INTERFACE] <mock-target>...)
#
# Public API. Links mock targets created by gentest_add_mocks() into <target>
# like target_link_libraries(), PRIVATE unless another scope is given, and runs
# the DEFS include-path check that gentest_attach_codegen() also runs:
# configure fails when two mock targets in <target>'s link graph include
# different DEFS files by the same include path.
#
# It works before or after gentest_attach_codegen(<target>). Mock targets
# linked first are found by gentest_attach_codegen() in the link graph. When
# gentest_attach_codegen() already ran, this function adds what a late link
# would otherwise miss: it orders <target>'s codegen after each mock target and
# its codegen, makes that codegen depend on the generated mock outputs (with
# single-config generators), passes the mock targets' named-module source
# mappings to it, and turns on module scanning for <target>'s generated
# non-module wrappers when a mock target carries named modules.
function(gentest_link_mocks target)
    if(NOT TARGET "${target}")
        message(FATAL_ERROR "gentest_link_mocks(${target}): target does not exist")
    endif()

    set(_gentest_scope "PRIVATE")
    set(_gentest_mock_targets ${ARGN})
    if(ARGN)
        list(GET ARGN 0 _gentest_first_arg)
        if(_gentest_first_arg STREQUAL "PRIVATE" OR _gentest_first_arg STREQUAL "PUBLIC" OR _gentest_first_arg STREQUAL "INTERFACE")
            set(_gentest_scope "${_gentest_first_arg}")
            list(REMOVE_AT _gentest_mock_targets 0)
        endif()
    endif()

    if(NOT _gentest_mock_targets)
        message(FATAL_ERROR
            "gentest_link_mocks(${target}): provide at least one explicit mock target. "
            "Usage: gentest_link_mocks(<target> [PRIVATE|PUBLIC|INTERFACE] <mock-target>...)")
    endif()

    target_link_libraries(${target} ${_gentest_scope} ${_gentest_mock_targets})

    _gentest_collect_codegen_dep_targets_from_link_graph(
        ${target}
        _gentest_unused_codegen_dep_targets
        _gentest_all_linked_explicit_mock_targets)
    _gentest_check_explicit_mock_defs_includes(${target} ${_gentest_all_linked_explicit_mock_targets})

    get_target_property(_gentest_consumer_codegen_dep "${target}" GENTEST_CODEGEN_DEP_TARGET)
    if(NOT _gentest_consumer_codegen_dep OR _gentest_consumer_codegen_dep MATCHES "-NOTFOUND$")
        return()
    endif()

    foreach(_gentest_mock_target IN LISTS _gentest_mock_targets)
        if(NOT TARGET "${_gentest_mock_target}")
            continue()
        endif()

        get_target_property(_gentest_mock_alias_target "${_gentest_mock_target}" ALIASED_TARGET)
        if(_gentest_mock_alias_target AND NOT _gentest_mock_alias_target STREQUAL "_gentest_mock_alias_target-NOTFOUND")
            set(_gentest_mock_target_actual "${_gentest_mock_alias_target}")
        else()
            set(_gentest_mock_target_actual "${_gentest_mock_target}")
        endif()

        get_target_property(_gentest_is_explicit_mock "${_gentest_mock_target_actual}" GENTEST_EXPLICIT_MOCK_TARGET)
        if(NOT _gentest_is_explicit_mock)
            continue()
        endif()

        _gentest_target_has_module_metadata("${_gentest_mock_target_actual}" _gentest_mock_has_module_metadata)
        if(_gentest_mock_has_module_metadata)
            _gentest_enable_nonmodule_wrapper_scanning(${target})
        endif()

        get_target_property(_gentest_mock_codegen_dep "${_gentest_mock_target_actual}" GENTEST_CODEGEN_DEP_TARGET)
        if(_gentest_mock_codegen_dep AND NOT _gentest_mock_codegen_dep MATCHES "-NOTFOUND$")
            add_dependencies(${_gentest_consumer_codegen_dep} ${_gentest_mock_codegen_dep})
        endif()
        add_dependencies(${_gentest_consumer_codegen_dep} ${_gentest_mock_target_actual})
        get_target_property(_gentest_mock_codegen_outputs "${_gentest_mock_target_actual}" GENTEST_CODEGEN_OUTPUTS)
        # Multi-config outputs deliberately carry $<CONFIG>.  Nested target
        # properties in a custom-command DEPENDS list are not expanded a
        # second time by CMake, so adding those paths would make Ninja look
        # for a literal '$<CONFIG>' file.  The codegen dependency target above
        # already owns every generated mock artifact and is configuration-aware.
        if(NOT CMAKE_CONFIGURATION_TYPES AND _gentest_mock_codegen_outputs AND NOT _gentest_mock_codegen_outputs MATCHES "-NOTFOUND$")
            _gentest_append_target_list_property(${target} GENTEST_CODEGEN_EXTRA_DEPENDS ${_gentest_mock_codegen_outputs})
        endif()
        list(APPEND _gentest_explicit_mock_targets_for_codegen "${_gentest_mock_target_actual}")
    endforeach()

    if(_gentest_explicit_mock_targets_for_codegen)
        _gentest_collect_external_module_source_mappings(_gentest_late_external_module_source_mappings
            ${_gentest_explicit_mock_targets_for_codegen})
        _gentest_append_external_module_source_args_property(${target} ${_gentest_late_external_module_source_mappings})
    endif()
endfunction()

# Resolve the target's scan inputs once. Keep intermediate source metadata local.
function(_gentest_select_codegen_inputs target)
    # Scan sources: explicit SOURCES preferred, otherwise pull from target and
    # any named module file sets attached to it. CMake only uses buildsystem
    # metadata for configure-time source shape; gentest_codegen owns source
    # parsing during the build.
    set(_gentest_scan_sources "${GENTEST_SOURCES}")
    # Relative SOURCES arguments start in the calling directory. Relative paths
    # on the target start in the directory that created it.
    get_target_property(_gentest_target_source_dir ${target} SOURCE_DIR)
    set(_gentest_scan_source_base "${CMAKE_CURRENT_SOURCE_DIR}")
    if(NOT _gentest_scan_sources)
        set(_gentest_scan_source_base "${_gentest_target_source_dir}")
    endif()
    set(_gentest_cxx_module_source_keys "")
    get_target_property(_gentest_module_sets ${target} CXX_MODULE_SETS)
    if(_gentest_module_sets AND NOT _gentest_module_sets MATCHES "-NOTFOUND$")
        foreach(_gentest_module_set IN LISTS _gentest_module_sets)
            get_target_property(_gentest_module_files ${target} CXX_MODULE_SET_${_gentest_module_set})
            if(NOT _gentest_module_files OR _gentest_module_files MATCHES "-NOTFOUND$")
                continue()
            endif()
            foreach(_gentest_module_file IN LISTS _gentest_module_files)
                if("${_gentest_module_file}" MATCHES "\\$<")
                    continue()
                endif()
                _gentest_normalize_path_and_key("${_gentest_module_file}" "${_gentest_target_source_dir}"
                    _gentest_module_file_abs _gentest_module_file_key)
                list(APPEND _gentest_cxx_module_source_keys "${_gentest_module_file_key}")
            endforeach()
        endforeach()
    endif()
    list(REMOVE_DUPLICATES _gentest_cxx_module_source_keys)

    if(GENTEST_MODULE_REGISTRATION)
        get_target_property(_gentest_scan_sources ${target} CXX_MODULE_SET_${GENTEST_FILE_SET})
        if(NOT _gentest_scan_sources OR _gentest_scan_sources MATCHES "-NOTFOUND$")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): FILE_SET '${GENTEST_FILE_SET}' does not exist or has no CXX_MODULES sources.")
        endif()
    elseif(NOT _gentest_scan_sources)
        get_target_property(_gentest_scan_sources ${target} SOURCES)

        if(_gentest_module_sets AND NOT _gentest_module_sets MATCHES "-NOTFOUND$")
            foreach(_gentest_module_set IN LISTS _gentest_module_sets)
                get_target_property(_gentest_module_files ${target} CXX_MODULE_SET_${_gentest_module_set})
                if(_gentest_module_files AND NOT _gentest_module_files MATCHES "-NOTFOUND$")
                    list(APPEND _gentest_scan_sources ${_gentest_module_files})
                endif()
            endforeach()
        endif()
    endif()
    if(NOT GENTEST_MODULE_REGISTRATION)
        get_target_property(_gentest_header_sets ${target} HEADER_SETS)
        if(_gentest_header_sets AND NOT _gentest_header_sets MATCHES "-NOTFOUND$")
            foreach(_gentest_header_set IN LISTS _gentest_header_sets)
                get_target_property(_gentest_header_files ${target} HEADER_SET_${_gentest_header_set})
                if(_gentest_header_files AND NOT _gentest_header_files MATCHES "-NOTFOUND$")
                    list(APPEND _gentest_scan_sources ${_gentest_header_files})
                endif()
            endforeach()
        endif()
    endif()
    if(NOT _gentest_scan_sources)
        message(FATAL_ERROR "gentest_attach_codegen(${target}): SOURCES not provided and target has no SOURCES property")
    endif()

    # Select translation units and named module interface units (no generator expressions).
    set(_gentest_tus "")
    set(_gentest_tu_source_entries "")
    set(_gentest_module_names "")
    set(_gentest_header_sources "")
    set(_gentest_header_source_entries "")
    set(_gentest_skipped_genex_sources "")
    set(_gentest_seen_scan_source_keys "")
    set(_gentest_seen_header_source_keys "")
    set(_gentest_module_extensions cppm ccm cxxm ixx mxx)
    foreach(_gentest_src IN LISTS _gentest_scan_sources)
        if("${_gentest_src}" MATCHES "\\$<")
            list(APPEND _gentest_skipped_genex_sources "${_gentest_src}")
            continue()
        endif()
        cmake_path(ABSOLUTE_PATH _gentest_src BASE_DIRECTORY "${_gentest_scan_source_base}")

        # An explicit language makes even a .hpp a compiled source. Otherwise
        # only header matching ignores case, since .C and .c differ.
        get_source_file_property(_gentest_language "${_gentest_src}" TARGET_DIRECTORY ${target} LANGUAGE)
        get_filename_component(_gentest_ext "${_gentest_src}" LAST_EXT)
        string(REGEX REPLACE "^[.]" "" _gentest_suffix "${_gentest_ext}")
        string(TOLOWER "${_gentest_suffix}" _gentest_header_ext)
        if(_gentest_language AND NOT _gentest_language STREQUAL "CXX")
            continue()
        elseif(NOT _gentest_language AND _gentest_header_ext MATCHES "^(h|hh|hpp|hxx|inl|ipp|tpp)$")
            _gentest_normalize_path_and_key("${_gentest_src}" "${_gentest_scan_source_base}" _gentest_src_abs _gentest_src_key)
            if(NOT _gentest_src_key IN_LIST _gentest_seen_header_source_keys)
                list(APPEND _gentest_seen_header_source_keys "${_gentest_src_key}")
                list(APPEND _gentest_header_source_entries "${_gentest_src}")
                list(APPEND _gentest_header_sources "${_gentest_src_abs}")
            endif()
            continue()
        elseif(NOT _gentest_language AND NOT _gentest_suffix IN_LIST CMAKE_CXX_SOURCE_FILE_EXTENSIONS
               AND NOT _gentest_suffix IN_LIST _gentest_module_extensions)
            continue()
        endif()
        _gentest_normalize_path_and_key("${_gentest_src}" "${_gentest_scan_source_base}" _gentest_src_abs _gentest_src_key)
        if(_gentest_src_key IN_LIST _gentest_seen_scan_source_keys)
            continue()
        endif()
        list(APPEND _gentest_seen_scan_source_keys "${_gentest_src_key}")

        set(_gentest_module_name "")
        get_source_file_property(_gentest_declared_module_name "${_gentest_src}" TARGET_DIRECTORY ${target} GENTEST_MODULE_NAME)
        if(_gentest_declared_module_name STREQUAL "NOTFOUND")
            get_source_file_property(_gentest_declared_module_name "${_gentest_src_abs}" TARGET_DIRECTORY ${target} GENTEST_MODULE_NAME)
        endif()
        if(_gentest_declared_module_name STREQUAL "NOTFOUND")
            set(_gentest_declared_module_name "")
        endif()

        set(_gentest_is_module FALSE)
        if(GENTEST_MODULE_REGISTRATION)
            set(_gentest_is_module TRUE)
        elseif(NOT _gentest_declared_module_name STREQUAL "")
            set(_gentest_is_module TRUE)
            set(_gentest_module_name "${_gentest_declared_module_name}")
        elseif(_gentest_src_key IN_LIST _gentest_cxx_module_source_keys)
            set(_gentest_is_module TRUE)
        elseif(_gentest_suffix IN_LIST _gentest_module_extensions)
            set(_gentest_is_module TRUE)
        endif()
        list(APPEND _gentest_tu_source_entries "${_gentest_src}")
        list(APPEND _gentest_tus "${_gentest_src_abs}")
        if(_gentest_is_module)
            if(GENTEST_MODULE_REGISTRATION)
                list(APPEND _gentest_module_names "__gentest_module_registration__")
            else()
                if(_gentest_module_name STREQUAL "")
                    string(MD5 _gentest_module_key "${_gentest_src_key}")
                    set(_gentest_module_name "__gentest_module_${_gentest_module_key}")
                endif()
                list(APPEND _gentest_module_names "${_gentest_module_name}")
            endif()
        else()
            list(APPEND _gentest_module_names "__gentest_no_module__")
        endif()
    endforeach()

    if(_gentest_skipped_genex_sources)
        string(JOIN "', '" _gentest_skipped_genex_joined ${_gentest_skipped_genex_sources})
        message(FATAL_ERROR
            "gentest_attach_codegen(${target}): generator-expression SOURCES entries are not supported because they can be skipped by "
            "codegen. Pass concrete files via SOURCES=... instead. Offending entries: '${_gentest_skipped_genex_joined}'")
    endif()

    # Targets with header registration may consist only of annotated headers. Their
    # generated registration sources are the target's translation units, so an
    # authored .cpp is not required; every header simply becomes a fallback
    # scan slot below. Named-module registration always owns an authored module
    # interface unit and still requires one here.
    if(NOT _gentest_tus AND (GENTEST_MODULE_REGISTRATION OR NOT _gentest_header_sources))
        message(FATAL_ERROR
            "gentest_attach_codegen(${target}): no C++ translation units, module units, or annotated headers found to scan")
    endif()

    # Do not infer wrapper module scanning from source text: target compile
    # definitions can make imports active/inactive. CMake target metadata is
    # the supported signal for module-aware targets.
    _gentest_target_has_module_metadata(${target} _gentest_target_module_context)
    if(NOT _gentest_target_module_context)
        _gentest_link_graph_has_explicit_mock_module_context(${target} _gentest_target_module_context)
    endif()
    set(_gentest_has_module_sources FALSE)
    foreach(_gentest_module_name IN LISTS _gentest_module_names)
        if(NOT _gentest_module_name STREQUAL "__gentest_no_module__")
            set(_gentest_has_module_sources TRUE)
            set(_gentest_target_module_context TRUE)
            break()
        endif()
    endforeach()

    set(_gentest_needs_module_scan "")
    foreach(_gentest_module_name IN LISTS _gentest_module_names)
        if(_gentest_module_name STREQUAL "__gentest_no_module__")
            list(APPEND _gentest_needs_module_scan "${_gentest_target_module_context}")
        else()
            list(APPEND _gentest_needs_module_scan TRUE)
        endif()
    endforeach()

    # Named-module test targets must select importer registration explicitly.
    # The only remaining TU transformation is private to explicit named-module
    # mock generation until that provider surface is emitted additively.
    set(_gentest_mode "header_declaration")
    if(GENTEST_MODULE_REGISTRATION)
        set(_gentest_mode "module_registration")
    endif()

    get_target_property(_gentest_is_explicit_mock_target ${target} GENTEST_EXPLICIT_MOCK_TARGET)
    if(_gentest_mode STREQUAL "header_declaration" AND _gentest_has_module_sources)
        if(_gentest_is_explicit_mock_target AND NOT _gentest_is_explicit_mock_target MATCHES "-NOTFOUND$")
            set(_gentest_mode "module_mock_provider")
        else()
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): this target contains named modules. "
                "Call gentest_attach_codegen(${target} MODULE_REGISTRATION FILE_SET <name> ...), and export each case and fixture type.")
        endif()
    endif()

    if(_gentest_mode STREQUAL "header_declaration")
        # This mode rejects sources with active named-module
        # imports. Disable CMake's module dependency scan and unity aggregation
        # for this target so GCC-only mapper/P1689 flags do not leak into its
        # compilation database and every authored slot keeps an exact clangd
        # command. Target properties are essential here: source properties are
        # directory-scoped and would poison another target that reuses a source
        # under a module-aware compile context.
        set_property(TARGET ${target} PROPERTY CXX_SCAN_FOR_MODULES OFF)
        set_property(TARGET ${target} PROPERTY UNITY_BUILD OFF)
    endif()

    set(_gentest_registration_scan_sources ${_gentest_tus})
    set(_gentest_registration_scan_source_entries ${_gentest_tu_source_entries})
    set(_gentest_registration_scan_slot_kinds "")
    foreach(_gentest_unused IN LISTS _gentest_tus)
        list(APPEND _gentest_registration_scan_slot_kinds "authored-tu")
    endforeach()
    if(_gentest_mode STREQUAL "header_declaration")
        list(APPEND _gentest_registration_scan_sources ${_gentest_header_sources})
        list(APPEND _gentest_registration_scan_source_entries ${_gentest_header_source_entries})
        foreach(_gentest_unused IN LISTS _gentest_header_sources)
            list(APPEND _gentest_registration_scan_slot_kinds "fallback-header")
        endforeach()
    endif()

    foreach(_field IN ITEMS mode tus tu_source_entries module_names needs_module_scan
            registration_scan_sources registration_scan_source_entries registration_scan_slot_kinds)
        set(_gentest_${_field} "${_gentest_${_field}}" PARENT_SCOPE)
    endforeach()
endfunction()

# Consume the inputs and output paths prepared by gentest_attach_codegen.
# Only the final dependencies are needed when attaching the generated sources.
function(_gentest_define_codegen_rules target)
    set(_gentest_codegen_scan_inputs "")
    if(_gentest_mode STREQUAL "header_declaration")
        set(_gentest_codegen_scan_inputs ${_gentest_registration_scan_sources})
    else()
        list(LENGTH _gentest_tus _gentest_tu_count)
        math(EXPR _gentest_last_tu "${_gentest_tu_count} - 1")
        foreach(_gentest_idx RANGE 0 ${_gentest_last_tu})
            list(GET _gentest_tus ${_gentest_idx} _gentest_src_abs)
            list(GET _gentest_tu_source_entries ${_gentest_idx} _gentest_src_entry)
            list(GET _gentest_module_names ${_gentest_idx} _gentest_module_name)
            if(_gentest_mode STREQUAL "module_mock_provider")
                list(GET _gentest_generated_sources ${_gentest_idx} _gentest_wrap_cpp)
            endif()

            if(_gentest_module_name STREQUAL "__gentest_no_module__")
                if(_gentest_mode STREQUAL "module_mock_provider")
                    list(APPEND _gentest_codegen_scan_inputs ${_gentest_wrap_cpp})
                else()
                    list(APPEND _gentest_codegen_scan_inputs ${_gentest_src_abs})
                endif()
            else()
                list(APPEND _gentest_codegen_scan_inputs ${_gentest_src_abs})
            endif()
        endforeach()
    endif()

    set(_gentest_codegen_deps "")
    if(_gentest_codegen_target)
        list(APPEND _gentest_codegen_deps ${_gentest_codegen_target})
    endif()
    set(_gentest_module_context_args "")
    if(CMAKE_GENERATOR MATCHES "^Ninja" AND NOT _gentest_mode STREQUAL "header_declaration")
        set(_gentest_provider_dir "${_gentest_output_dir}/module-providers")
        _gentest_add_module_provider_commands(${target} "${_gentest_provider_dir}/compile_commands.json")
        list(APPEND _gentest_codegen_deps "${_gentest_provider_dir}/compile_commands.json")
        list(APPEND _gentest_module_context_args "--module-provider-compdb=${_gentest_provider_dir}")
        _gentest_collect_codegen_dep_targets_from_link_graph(${target}
            _gentest_linked_codegen_dep_targets _gentest_linked_explicit_mock_targets)
    else()
        _gentest_collect_codegen_dep_targets_from_link_graph(${target}
            _gentest_linked_codegen_dep_targets _gentest_linked_explicit_mock_targets _gentest_linked_module_files)
        foreach(_gentest_files IN LISTS _gentest_linked_module_files)
            list(APPEND _gentest_module_context_args "$<LIST:TRANSFORM,${_gentest_files},PREPEND,--external-module-file=>")
        endforeach()
        list(APPEND _gentest_codegen_deps ${_gentest_linked_module_files})
    endif()

    list(APPEND _gentest_codegen_deps ${_gentest_linked_codegen_dep_targets})
    _gentest_check_explicit_mock_defs_includes(${target} ${target} ${_gentest_linked_explicit_mock_targets})
    _gentest_collect_external_module_source_mappings(_gentest_external_module_source_mappings ${_gentest_linked_codegen_dep_targets})
    set_property(TARGET ${target} PROPERTY GENTEST_CODEGEN_EXTERNAL_MODULE_SOURCE_ARGS "")
    _gentest_append_external_module_source_args_property(${target} ${_gentest_external_module_source_mappings})
    if(_gentest_config_compdb)
        list(APPEND _gentest_codegen_deps _gentest_config_compile_commands "${_gentest_config_compdb}")
    endif()

    _gentest_make_codegen_command_launcher("${_gentest_codegen_executable}" _command_launcher)
    set(_gentest_codegen_tool_depends "")
    if(_gentest_codegen_target)
        list(APPEND _gentest_codegen_tool_depends "${_gentest_codegen_target}")
    elseif(NOT "${_gentest_codegen_executable}" MATCHES "\\$<")
        list(APPEND _gentest_codegen_tool_depends "${_gentest_codegen_executable}")
    endif()

    set(_command
        --require-benchmark-api-version=1
        --depfile ${_gentest_depfile}
        --source-root ${CMAKE_SOURCE_DIR})
    if(_gentest_codegen_compdb_dir)
        list(APPEND _command --compdb ${_gentest_codegen_compdb_dir})
    endif()
    list(APPEND _command --mock-backend ${_gentest_mock_backend})
    foreach(_gentest_mock_include_root IN LISTS GENTEST_MOCK_INCLUDE_ROOTS)
        if("${_gentest_mock_include_root}" MATCHES "\\$<")
            # Roots may be generator expressions that expand to include-directory lists.
            list(APPEND _command
                "$<$<BOOL:${_gentest_mock_include_root}>:$<LIST:TRANSFORM,${_gentest_mock_include_root},PREPEND,--mock-include-root=>>")
        else()
            # A comma in a path would separate the parameters of an expression.
            list(APPEND _command "--mock-include-root=${_gentest_mock_include_root}")
        endif()
    endforeach()
    if(_gentest_mock_registry AND _gentest_mock_impl)
        list(APPEND _command
            --mock-registry ${_gentest_mock_registry}
            --mock-impl ${_gentest_mock_impl})
    endif()

    if(_gentest_artifact_manifest)
        _gentest_supports_codegen_option(prune-registrations "${_gentest_codegen_target}" "${_gentest_codegen_executable}" _can_prune)
        if(_can_prune)
            list(APPEND _command --prune-registrations)
        endif()
    endif()

    if(_gentest_mode STREQUAL "module_registration")
        list(APPEND _command --tu-out-dir ${_gentest_output_dir})
        list(APPEND _command --artifact-manifest ${_gentest_artifact_manifest})

        # The extra module costs more than it saves on small suites.
        list(LENGTH _gentest_tus _registration_count)
        get_target_property(_registration_target_type ${target} TYPE)
        # Clang 20 can emit duplicate __gthread_yield definitions when a
        # wrapper imports both the support module and an async test module.
        if(_registration_count GREATER_EQUAL 12 AND _registration_target_type STREQUAL "EXECUTABLE"
           AND CMAKE_VERSION VERSION_GREATER_EQUAL 4.5 AND CMAKE_GENERATOR STREQUAL "Ninja"
           AND CMAKE_SYSTEM_NAME STREQUAL "Linux" AND NOT CMAKE_CROSSCOMPILING
           AND CMAKE_CXX_COMPILER_ID STREQUAL "Clang" AND CMAKE_CXX_COMPILER_VERSION VERSION_GREATER_EQUAL 21)
            _gentest_supports_codegen_option(shared-registration "${_gentest_codegen_target}" "${_gentest_codegen_executable}" _can_share)
            if(_can_share)
                get_target_property(_registration_dir ${target} BINARY_DIR)
                if(TARGET gentest::registration AND _registration_dir STREQUAL CMAKE_CURRENT_BINARY_DIR)
                    # Preserve the caller's choice of plain or keyword target_link_libraries.
                    set_property(TARGET ${target} APPEND PROPERTY LINK_LIBRARIES gentest::registration)
                else()
                    # A directory-scoped import may not be visible where the executable was created.
                    target_sources(${target} PRIVATE FILE_SET gentest_registration_support TYPE CXX_MODULES
                        BASE_DIRS "${CMAKE_CURRENT_FUNCTION_LIST_DIR}"
                        FILES "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/registration.cppm")
                endif()
                list(APPEND _command --shared-registration)
            endif()
        endif()

        _gentest_prepare_module_importer("${target}" "${_gentest_target_id}"
            "${_gentest_codegen_target}" "${_gentest_codegen_executable}" _gentest_import_object _gentest_import_objects ${_gentest_tus})
        if(_gentest_import_object)
            list(APPEND _gentest_codegen_deps "${_gentest_import_object}")
            list(APPEND _command "--cmake-module-map=${CMAKE_CXX_COMPILER_VERSION}:${_gentest_import_object}.modmap")
        endif()
        if(GENTEST_CODEGEN_REUSE_MODULES AND CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
            list(APPEND _command --reuse-modules)
        endif()
        set_property(TARGET ${target} APPEND PROPERTY ADDITIONAL_CLEAN_FILES
            "${_gentest_output_dir}/.gentest-module" "${_gentest_output_dir}/.gentest-discovery")

        # Collect mock uses and tests in the same Clang invocation so both
        # checks share the compiled module dependencies.
        set(_gentest_mock_registration_manifest "${_gentest_output_dir}/${_gentest_target_id}.mock_manifest.json")
        list(APPEND _command --discover-mocks --mock-manifest-output ${_gentest_mock_registration_manifest})
        foreach(_gentest_wrap_header IN LISTS _gentest_wrapper_headers)
            list(APPEND _command --tu-header-output ${_gentest_wrap_header})
        endforeach()
        foreach(_gentest_reg_cpp IN LISTS _gentest_generated_sources)
            list(APPEND _command --module-registration-output ${_gentest_reg_cpp})
        endforeach()
        foreach(_gentest_context_id IN LISTS _gentest_compile_context_ids)
            list(APPEND _command --compile-context-id "${_gentest_context_id}")
        endforeach()
    elseif(_gentest_mode STREQUAL "header_declaration")
        list(APPEND _command --tu-out-dir ${_gentest_output_dir})
        list(APPEND _command --artifact-manifest ${_gentest_artifact_manifest})
        list(LENGTH _gentest_registration_scan_sources _gentest_slot_count)
        if(GENTEST_CODEGEN_INCREMENTAL AND _gentest_slot_count GREATER 1)
            _gentest_supports_codegen_option(incremental "${_gentest_codegen_target}" "${_gentest_codegen_executable}" _supports_incremental)
            if(_supports_incremental)
                list(APPEND _command --incremental)
            endif()
        endif()

        # A previous configuration may have cached more inputs or enabled reuse.
        set_property(TARGET ${target} APPEND PROPERTY ADDITIONAL_CLEAN_FILES "${_gentest_output_dir}/.gentest-discovery")

        _gentest_supports_codegen_option(header-registration-output "${_gentest_codegen_target}" "${_gentest_codegen_executable}" _header_output)
        if(_header_output)
            set(_registration_option --header-registration-output)
        else()
            set(_registration_option --textual-registration-output)
        endif()
        foreach(_gentest_registration_cpp IN LISTS _gentest_generated_sources)
            list(APPEND _command ${_registration_option} ${_gentest_registration_cpp})
        endforeach()
        foreach(_gentest_context_id IN LISTS _gentest_compile_context_ids)
            list(APPEND _command --compile-context-id "${_gentest_context_id}")
        endforeach()
        foreach(_gentest_slot_kind IN LISTS _gentest_registration_scan_slot_kinds)
            list(APPEND _command --scan-slot-kind "${_gentest_slot_kind}")
        endforeach()
    else()
        list(APPEND _command --tu-out-dir ${_gentest_output_dir})
        foreach(_gentest_wrap_header IN LISTS _gentest_wrapper_headers)
            list(APPEND _command --tu-header-output ${_gentest_wrap_header})
        endforeach()
        foreach(_gentest_wrap_cpp IN LISTS _gentest_generated_sources)
            list(APPEND _command --module-wrapper-output ${_gentest_wrap_cpp})
        endforeach()
    endif()
    foreach(_gentest_mock_registry_domain_output IN LISTS _gentest_mock_registry_domain_outputs)
        list(APPEND _command --mock-domain-registry-output ${_gentest_mock_registry_domain_output})
    endforeach()
    foreach(_gentest_mock_impl_domain_output IN LISTS _gentest_mock_impl_domain_outputs)
        list(APPEND _command --mock-domain-impl-output ${_gentest_mock_impl_domain_output})
    endforeach()
    if(NOT "${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}" STREQUAL "")
        list(APPEND _command
            --mock-aggregate-module-output ${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}
            --mock-aggregate-module-name ${GENTEST_MOCK_AGGREGATE_MODULE_NAME})
    endif()

    if(GENTEST_STRICT_FIXTURE)
        list(APPEND _command --strict-fixture)
    endif()
    if(GENTEST_QUIET_CLANG)
        list(APPEND _command --quiet-clang)
    endif()
    if(_gentest_attach_discovers_mocks AND NOT _gentest_mode STREQUAL "module_registration")
        list(APPEND _command --discover-mocks)
    endif()
    set(_gentest_clang_scan_deps "")
    if(_gentest_mode STREQUAL "module_registration" OR _gentest_mode STREQUAL "module_mock_provider")
        _gentest_resolve_codegen_clang_scan_deps(_gentest_clang_scan_deps)
        if("${_gentest_clang_scan_deps}" STREQUAL "")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): named-module codegen requires clang-scan-deps. "
                "Install it with the host LLVM toolchain, or configure GENTEST_CODEGEN_CLANG_SCAN_DEPS with its path.")
        endif()
        if(EXISTS "${_gentest_clang_scan_deps}" AND NOT IS_DIRECTORY "${_gentest_clang_scan_deps}")
            list(APPEND _gentest_codegen_tool_depends "${_gentest_clang_scan_deps}")
        endif()
    endif()
    _gentest_append_codegen_module_context_args(_command ${target} "${_gentest_clang_scan_deps}" ${_gentest_module_context_args})

    if(_gentest_mode STREQUAL "module_mock_provider" OR _gentest_mode STREQUAL "header_declaration")
        # Explicit module mock providers scan their generated provider units;
        # additive mode scans authored TUs and fallback headers under their
        # predeclared registration slots. Both lists are already aligned with
        # target-unique compdb entries.
        list(APPEND _command ${_gentest_codegen_scan_inputs})
    else()
        list(APPEND _command ${_gentest_tus})
    endif()

    # cmd.exe accepts 8,191 characters, which about 25 test files exceed. The
    # parser arguments stay on the command line: codegen looks for "--" there.
    if(CMAKE_HOST_WIN32)
        set(_gentest_codegen_rsp "${_gentest_output_dir}/${_gentest_target_id}.codegen.$<CONFIG>.rsp")
        _gentest_generate_codegen_response_file(${target} "${_gentest_codegen_rsp}" ${_command})
        list(APPEND _gentest_codegen_deps "${_gentest_codegen_rsp}")
        set(_command "@${_gentest_codegen_rsp}")
    endif()

    list(APPEND _command --)
    list(APPEND _command ${_gentest_source_inspection_clang_args})
    list(APPEND _command ${_gentest_source_inspection_system_include_args})

    cmake_policy(PUSH)
    if(POLICY CMP0171)
        cmake_policy(SET CMP0171 NEW)
    endif()

    if(_gentest_mode STREQUAL "module_registration")
        set(_gentest_codegen_outputs
            ${_gentest_wrapper_headers}
            ${_gentest_generated_sources}
            ${_gentest_artifact_manifest}
            ${_gentest_mock_registration_manifest})
    elseif(_gentest_mode STREQUAL "header_declaration")
        set(_gentest_codegen_outputs
            ${_gentest_generated_sources}
            ${_gentest_artifact_manifest}
            ${_gentest_mock_registry}
            ${_gentest_mock_impl}
            ${_gentest_mock_registry_domain_outputs}
            ${_gentest_mock_impl_domain_outputs})
    else()
        set(_gentest_codegen_outputs
            ${_gentest_wrapper_headers}
            ${_gentest_module_wrapper_outputs}
            ${_gentest_mock_registry}
            ${_gentest_mock_impl}
            ${_gentest_mock_registry_domain_outputs}
            ${_gentest_mock_impl_domain_outputs})
        if(NOT "${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}" STREQUAL "")
            list(APPEND _gentest_codegen_outputs ${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT})
        endif()
    endif()
    set(_gentest_codegen_target_depends ${_gentest_codegen_outputs})
    set_property(TARGET ${target} PROPERTY GENTEST_CODEGEN_OUTPUTS "${_gentest_codegen_outputs}")
    set_property(TARGET ${target} PROPERTY GENTEST_CODEGEN_EXTRA_DEPENDS "")
    set(_gentest_codegen_input_dependencies ${_gentest_tus})
    if(_gentest_mode STREQUAL "header_declaration")
        set(_gentest_codegen_input_dependencies ${_gentest_registration_scan_sources})
    endif()
    set(_gentest_custom_command_args
        OUTPUT ${_gentest_codegen_outputs}
        COMMAND "${CMAKE_COMMAND}" -E make_directory "${_gentest_output_dir}"
        COMMAND ${_command_launcher} ${_command}
        COMMAND_EXPAND_LISTS
        DEPENDS
            ${_gentest_codegen_deps}
            ${_gentest_codegen_tool_depends}
            ${_gentest_codegen_input_dependencies}
            ${GENTEST_DEPENDS}
            "$<$<BOOL:$<TARGET_PROPERTY:${target},GENTEST_CODEGEN_EXTRA_DEPENDS>>:$<TARGET_PROPERTY:${target},GENTEST_CODEGEN_EXTRA_DEPENDS>>"
        COMMENT "Running gentest_codegen for target ${target}"
        VERBATIM)
    if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
        list(APPEND _gentest_custom_command_args DEPFILE ${_gentest_depfile})
    endif()
    if(POLICY CMP0171)
        list(APPEND _gentest_custom_command_args CODEGEN)
    endif()
    add_custom_command(${_gentest_custom_command_args})
    unset(_gentest_custom_command_args)

    if(_gentest_mode STREQUAL "module_registration")
        set(_gentest_manifest_validation_stamp "${_gentest_output_dir}/${_gentest_target_id}.artifact_manifest.validated")
        set(_gentest_manifest_source_kinds "")
        foreach(_gentest_unused IN LISTS _gentest_tus)
            list(APPEND _gentest_manifest_source_kinds "module-primary-interface")
        endforeach()
        _gentest_make_artifact_manifest_validation_args(
            MANIFEST "${_gentest_artifact_manifest}"
            STAMP "${_gentest_manifest_validation_stamp}"
            INCLUDE_DIR "${_gentest_output_dir}"
            DEPFILE "${_gentest_depfile}"
            TARGET_ATTACHMENT "private-generated-source"
            ARTIFACT_ROLE "registration"
            COMPILE_AS "cxx-module-importer-registration"
            REQUIRES_MODULE_SCAN "ON"
            COMPDB "${_gentest_codegen_compdb_dir}"
            SOURCES ${_gentest_tus}
            SOURCE_KINDS ${_gentest_manifest_source_kinds}
            REGISTRATION_OUTPUTS ${_gentest_generated_sources}
            HEADERS ${_gentest_wrapper_headers}
            COMPILE_CONTEXT_IDS ${_gentest_compile_context_ids}
            SOURCE_REGISTRATION_OUTPUTS ${_gentest_generated_sources}
            OUT_ARGS _gentest_manifest_validation_args)
        _gentest_add_artifact_manifest_validation_command(
            STAMP "${_gentest_manifest_validation_stamp}"
            COMMAND_LAUNCHER ${_command_launcher}
            VALIDATION_ARGS ${_gentest_manifest_validation_args}
            DEPENDS
                ${_gentest_codegen_outputs}
                ${_gentest_codegen_tool_depends}
            COMMENT "Validating gentest_codegen artifact manifest for target ${target}")
        list(APPEND _gentest_codegen_target_depends "${_gentest_manifest_validation_stamp}")
    elseif(_gentest_mode STREQUAL "header_declaration")
        set(_gentest_manifest_validation_stamp "${_gentest_output_dir}/${_gentest_target_id}.artifact_manifest.validated")
        set(_gentest_manifest_source_kinds "")
        foreach(_gentest_unused IN LISTS _gentest_registration_scan_sources)
            list(APPEND _gentest_manifest_source_kinds "cxx-header-declaration-registration")
        endforeach()
        _gentest_make_artifact_manifest_validation_args(
            MANIFEST "${_gentest_artifact_manifest}"
            STAMP "${_gentest_manifest_validation_stamp}"
            INCLUDE_DIR "${_gentest_output_dir}"
            DEPFILE "${_gentest_depfile}"
            TARGET_ATTACHMENT "append-generated-source"
            ARTIFACT_ROLE "registration"
            COMPILE_AS "cxx-header-declaration-registration"
            REQUIRES_MODULE_SCAN "OFF"
            INCLUDES_AUTHORED_SOURCE "OFF"
            REPLACES_AUTHORED_SOURCE "OFF"
            SOURCES ${_gentest_registration_scan_sources}
            SOURCE_KINDS ${_gentest_manifest_source_kinds}
            REGISTRATION_OUTPUTS ${_gentest_generated_sources}
            COMPILE_CONTEXT_IDS ${_gentest_compile_context_ids}
            SCAN_SLOT_KINDS ${_gentest_registration_scan_slot_kinds}
            SOURCE_REGISTRATION_OUTPUTS ${_gentest_generated_sources}
            OUT_ARGS _gentest_manifest_validation_args)
        _gentest_add_artifact_manifest_validation_command(
            STAMP "${_gentest_manifest_validation_stamp}"
            COMMAND_LAUNCHER ${_command_launcher}
            VALIDATION_ARGS ${_gentest_manifest_validation_args}
            DEPENDS
                ${_gentest_codegen_outputs}
                ${_gentest_codegen_tool_depends}
            COMMENT "Validating generated files for target ${target}")
        list(APPEND _gentest_codegen_target_depends "${_gentest_manifest_validation_stamp}")
    endif()

    cmake_policy(POP)
    set(_gentest_codegen_target_depends "${_gentest_codegen_target_depends}" PARENT_SCOPE)
    set(_gentest_import_objects "${_gentest_import_objects}" PARENT_SCOPE)
endfunction()

# Collect the targets reached from <target>'s LINK_LIBRARIES through the links
# that each one passes on. Generator expressions are not resolved.
function(_gentest_collect_linked_targets target out)
    get_filename_component(gentest_source_dir "${CMAKE_CURRENT_FUNCTION_LIST_DIR}/../.." ABSOLUTE)
    set(result "")
    set(visited "${target}")
    get_property(queue TARGET ${target} PROPERTY LINK_LIBRARIES)
    get_property(reached TARGET ${target} PROPERTY GENTEST_CODEGEN_REACHED_TARGETS)
    list(APPEND queue ${reached})

    while(NOT "${queue}" STREQUAL "")
        list(POP_FRONT queue library)
        if(NOT TARGET "${library}")
            continue()
        endif()
        get_target_property(aliased "${library}" ALIASED_TARGET)
        if(aliased)
            set(library "${aliased}")
        endif()
        if(library IN_LIST visited)
            continue()
        endif()
        list(APPEND visited "${library}")

        # An in-tree gentest runtime generates no headers for tests to include.
        # Waiting for it would only delay codegen.
        get_target_property(library_source_dir "${library}" SOURCE_DIR)
        if(library_source_dir STREQUAL gentest_source_dir OR library_source_dir STREQUAL "${gentest_source_dir}/src")
            continue()
        endif()

        list(APPEND result "${library}")
        get_property(links TARGET "${library}" PROPERTY INTERFACE_LINK_LIBRARIES)
        list(APPEND queue ${links})
    endwhile()
    set(${out} "${result}" PARENT_SCOPE)
endfunction()

# Remove the <libraries> that already wait for <codegen_target>. Static
# libraries may link each other in a cycle, but CMake rejects a cycle that
# passes through the codegen target. One walk serves all libraries, because
# large projects have many of them.
function(_gentest_remove_codegen_dependents codegen_target libraries out)
    set(properties LINK_LIBRARIES INTERFACE_LINK_LIBRARIES MANUALLY_ADDED_DEPENDENCIES)
    foreach(library IN LISTS libraries)
        set("gentest_visited_${library}" TRUE)
    endforeach()
    set(queue "${libraries}")
    while(NOT "${queue}" STREQUAL "")
        list(POP_FRONT queue current)
        set(links "")
        foreach(property IN LISTS properties)
            get_property(entries TARGET "${current}" PROPERTY ${property})
            list(APPEND links ${entries})
        endforeach()
        list(REMOVE_DUPLICATES links)
        foreach(link IN LISTS links)
            # Every target named in a generator expression counts. One that is
            # not linked can only leave out an ordering, never break configuration.
            set(names "${link}")
            if(link MATCHES "[<>]")
                string(REGEX MATCHALL "[A-Za-z0-9_.+-]+(::[A-Za-z0-9_.+-]+)*" names "${link}")
            endif()
            foreach(name IN LISTS names)
                if(NOT TARGET "${name}")
                    continue()
                endif()
                get_target_property(aliased "${name}" ALIASED_TARGET)
                if(aliased)
                    set(name "${aliased}")
                endif()
                list(APPEND "gentest_dependents_${name}" "${current}")
                if(NOT DEFINED "gentest_visited_${name}")
                    set("gentest_visited_${name}" TRUE)
                    list(APPEND queue "${name}")
                endif()
            endforeach()
        endforeach()
    endwhile()

    # Go back from the codegen target to everything that depends on it.
    set(queue "${codegen_target}")
    while(NOT "${queue}" STREQUAL "")
        list(POP_FRONT queue current)
        list(REMOVE_ITEM libraries "${current}")
        list(APPEND queue ${gentest_dependents_${current}})
        unset("gentest_dependents_${current}")
    endwhile()
    set(${out} "${libraries}" PARENT_SCOPE)
endfunction()

# A linked target may generate a header that the tests include. The codegen
# command belongs to both <target> and its codegen target, and CMake orders such
# a command only after dependencies they have in common; <target> alone linking
# the producer is not enough. This adds build order, not a rerun on each relink.
function(_gentest_order_codegen_after_linked_targets target)
    get_target_property(codegen_target ${target} GENTEST_CODEGEN_DEP_TARGET)
    get_target_property(codegen_dir ${codegen_target} SOURCE_DIR)
    _gentest_collect_linked_targets(${target} libraries)
    _gentest_remove_codegen_dependents(${codegen_target} "${libraries}" libraries)
    foreach(library IN LISTS libraries)
        get_target_property(imported "${library}" IMPORTED)
        get_target_property(global "${library}" IMPORTED_GLOBAL)
        if(imported AND NOT global)
            # The codegen target has to see the import too. CMake follows the
            # add_dependencies() of an imported target to what builds it.
            if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL codegen_dir)
                continue()
            endif()
        elseif(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
            # Links added later could still turn this into a cycle. Leave it to
            # the last step, which may not see the import that leads here.
            set_property(TARGET ${target} APPEND PROPERTY GENTEST_CODEGEN_REACHED_TARGETS "${library}")
            continue()
        endif()
        add_dependencies(${codegen_target} "${library}")
    endforeach()
endfunction()

# List the files on <target> that codegen would scan, as absolute paths.
function(_gentest_collect_target_scan_files target file_set out)
    if(file_set)
        get_property(entries TARGET ${target} PROPERTY CXX_MODULE_SET_${file_set})
    else()
        get_property(entries TARGET ${target} PROPERTY SOURCES)
        get_property(header_sets TARGET ${target} PROPERTY HEADER_SETS)
        foreach(header_set IN LISTS header_sets)
            get_property(headers TARGET ${target} PROPERTY HEADER_SET_${header_set})
            list(APPEND entries ${headers})
        endforeach()
    endif()

    get_target_property(source_dir ${target} SOURCE_DIR)
    set(files "")
    foreach(entry IN LISTS entries)
        if("${entry}" MATCHES "\\$<")
            continue()
        endif()
        cmake_path(ABSOLUTE_PATH entry BASE_DIRECTORY "${source_dir}" NORMALIZE)

        # Skip generated files, which other tools may append at any time.
        get_source_file_property(generated "${entry}" TARGET_DIRECTORY ${target} GENERATED)
        get_source_file_property(language "${entry}" TARGET_DIRECTORY ${target} LANGUAGE)
        if(generated OR (language AND NOT language STREQUAL "CXX"))
            continue()
        endif()
        if(language OR entry MATCHES "[.]([hH]|hh|hpp|hxx|inl|ipp|tpp|C|cc|cpp|cxx|c[+][+]|cppm|ccm|cxxm|ixx|mxx)$")
            list(APPEND files "${entry}")
        endif()
    endforeach()
    set(${out} "${files}" PARENT_SCOPE)
endfunction()

# Sources and links can be added to a target until the whole project is
# configured, so these steps run after the top-level CMakeLists.txt.
function(_gentest_finalize_codegen target scans_target_files file_set)
    _gentest_order_codegen_after_linked_targets(${target})
    if(NOT scans_target_files)
        return()
    endif()

    get_property(scanned TARGET ${target} PROPERTY GENTEST_CODEGEN_SCAN_FILES)
    _gentest_collect_target_scan_files(${target} "${file_set}" late_files)
    list(REMOVE_ITEM late_files ${scanned})
    if(late_files)
        list(REMOVE_DUPLICATES late_files)
        list(JOIN late_files "\n  " late_files)
        set(advice "Add them before gentest_attach_codegen().")
        if(NOT file_set)
            string(APPEND advice " To scan only some files, pass those to SOURCES.")
        endif()
        message(WARNING
            "gentest_attach_codegen(${target}): these files were added to the target after the call, so their tests are not registered:\n"
            "  ${late_files}\n"
            "${advice}")
    endif()
endfunction()

function(gentest_attach_codegen target)
    foreach(_gentest_removed_arg IN LISTS ARGN)
        if(_gentest_removed_arg STREQUAL "OUTPUT")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): OUTPUT manifest/single-TU mode was removed in gentest 2.0.0. "
                "Omit OUTPUT to use header registration. Use OUTPUT_DIR to choose where to write generated files.")
        endif()
        if(_gentest_removed_arg STREQUAL "NO_INCLUDE_SOURCES")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): NO_INCLUDE_SOURCES was removed with legacy manifest mode in gentest 2.0.0. "
                "gentest compiles your source files separately from the generated registration files.")
        endif()
    endforeach()

    set(options STRICT_FIXTURE QUIET_CLANG MODULE_REGISTRATION LINKED_WHOLE_ARCHIVE)
    set(one_value_args OUTPUT_DIR ENTRY FILE_SET MOCK_BACKEND MOCK_AGGREGATE_MODULE_NAME MOCK_AGGREGATE_MODULE_OUTPUT)
    set(multi_value_args SOURCES CLANG_ARGS DEPENDS MOCK_INCLUDE_ROOTS)
    cmake_parse_arguments(GENTEST "${options}" "${one_value_args}" "${multi_value_args}" ${ARGN})
    if(GENTEST_UNPARSED_ARGUMENTS)
        message(WARNING "gentest_attach_codegen(${target}): ignoring unknown arguments: ${GENTEST_UNPARSED_ARGUMENTS}")
    endif()

    if(NOT GENTEST_ENTRY)
        set(GENTEST_ENTRY gentest::run_all_tests)
    endif()

    _gentest_make_codegen_target_id("${target}" _gentest_target_id)
    set_property(TARGET ${target} PROPERTY GENTEST_CODEGEN_TARGET_ID "${_gentest_target_id}")
    get_target_property(_gentest_attach_discovers_mocks ${target} GENTEST_EXPLICIT_MOCK_TARGET)
    if(NOT _gentest_attach_discovers_mocks OR _gentest_attach_discovers_mocks MATCHES "-NOTFOUND$")
        set(_gentest_attach_discovers_mocks FALSE)
    endif()

    # Nothing refers to the generated registration objects by name, so a linker
    # leaves them in the archive.
    get_target_property(_gentest_target_type ${target} TYPE)
    if(_gentest_target_type STREQUAL "STATIC_LIBRARY" AND NOT _gentest_attach_discovers_mocks AND NOT GENTEST_LINKED_WHOLE_ARCHIVE)
        message(WARNING
            "gentest_attach_codegen(${target}): the linker drops tests registered in a static library unless every "
            "executable links the whole archive. Make ${target} an OBJECT library, or link it with "
            "\"$<LINK_LIBRARY:WHOLE_ARCHIVE,${target}>\" and pass LINKED_WHOLE_ARCHIVE to this call.")
    endif()

    if(GENTEST_MODULE_REGISTRATION)
        if(NOT GENTEST_FILE_SET)
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): MODULE_REGISTRATION requires FILE_SET <name>.")
        endif()
        if(GENTEST_SOURCES)
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): MODULE_REGISTRATION selects sources from FILE_SET; SOURCES is not supported.")
        endif()
    elseif(GENTEST_FILE_SET)
        message(FATAL_ERROR
            "gentest_attach_codegen(${target}): FILE_SET is only valid with MODULE_REGISTRATION.")
    endif()
    if(NOT "${GENTEST_MOCK_AGGREGATE_MODULE_NAME}" STREQUAL "" OR NOT "${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}" STREQUAL "")
        if("${GENTEST_MOCK_AGGREGATE_MODULE_NAME}" STREQUAL "" OR "${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}" STREQUAL "")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): MOCK_AGGREGATE_MODULE_NAME and MOCK_AGGREGATE_MODULE_OUTPUT must be provided together.")
        endif()
        if(GENTEST_MODULE_REGISTRATION)
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): MOCK_AGGREGATE_MODULE_* is only valid with TU-wrapper mock generation.")
        endif()
        if("${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}" MATCHES "\\$<")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): MOCK_AGGREGATE_MODULE_OUTPUT contains generator expressions, which is not supported. "
                "Pass a concrete path.")
        endif()
    endif()
    _gentest_normalize_mock_backend(
        "${GENTEST_MOCK_BACKEND}"
        "gentest_attach_codegen(${target}): MOCK_BACKEND"
        _gentest_mock_backend)

    _gentest_resolve_codegen_backend(
        TARGET ${target}
        OUT_CODEGEN_TARGET _gentest_codegen_target
        OUT_CODEGEN_EXECUTABLE _gentest_codegen_executable
        OUT_CODEGEN_BACKEND_KIND _gentest_codegen_backend_kind)
    _gentest_collect_common_codegen_clang_args(_gentest_source_inspection_clang_args)
    _gentest_collect_common_codegen_system_include_args(_gentest_source_inspection_system_include_args)

    _gentest_select_codegen_inputs("${target}")
    set(_gentest_generated_sources "")
    set(_gentest_wrapper_headers "")
    set(_gentest_extra_cpp "")
    set(_gentest_artifact_manifest "")
    set(_gentest_compile_context_ids "")
    if(_gentest_mode STREQUAL "module_registration")
        _gentest_prepare_module_registration_mode(
            TARGET ${target}
            TARGET_ID ${_gentest_target_id}
            OUTPUT_DIR "${GENTEST_OUTPUT_DIR}"
            TUS ${_gentest_tus}
            TU_SOURCE_ENTRIES ${_gentest_tu_source_entries}
            NEEDS_MODULE_SCAN ${_gentest_needs_module_scan}
            OUT_OUTPUT_ROOT _gentest_output_root
            OUT_OUTPUT_DIR _gentest_output_dir
            OUT_REGISTRATION_CPP _gentest_generated_sources
            OUT_WRAPPER_HEADERS _gentest_wrapper_headers
            OUT_MANIFEST _gentest_artifact_manifest
            OUT_COMPILE_CONTEXT_IDS _gentest_compile_context_ids)
    elseif(_gentest_mode STREQUAL "header_declaration")
        _gentest_prepare_header_declaration_mode(
            TARGET ${target}
            TARGET_ID ${_gentest_target_id}
            OUTPUT_DIR "${GENTEST_OUTPUT_DIR}"
            TUS ${_gentest_registration_scan_sources}
            TU_SOURCE_ENTRIES ${_gentest_registration_scan_source_entries}
            OUT_OUTPUT_ROOT _gentest_output_root
            OUT_OUTPUT_DIR _gentest_output_dir
            OUT_REGISTRATION_CPP _gentest_generated_sources
            OUT_MANIFEST _gentest_artifact_manifest
            OUT_COMPILE_CONTEXT_IDS _gentest_compile_context_ids)
    else()
        _gentest_prepare_tu_mode(
            TARGET ${target}
            TARGET_ID ${_gentest_target_id}
            OUTPUT_DIR "${GENTEST_OUTPUT_DIR}"
            TUS ${_gentest_tus}
            TU_SOURCE_ENTRIES ${_gentest_tu_source_entries}
            MODULE_NAMES ${_gentest_module_names}
            NEEDS_MODULE_SCAN ${_gentest_needs_module_scan}
            OUT_OUTPUT_ROOT _gentest_output_root
            OUT_OUTPUT_DIR _gentest_output_dir
            OUT_WRAPPER_CPP _gentest_generated_sources
            OUT_WRAPPER_HEADERS _gentest_wrapper_headers
            OUT_EXTRA_CPP _gentest_extra_cpp
            OUT_ARTIFACT_MANIFEST _gentest_artifact_manifest
            OUT_COMPILE_CONTEXT_IDS _gentest_compile_context_ids)
    endif()

    if(CMAKE_CONFIGURATION_TYPES AND NOT "${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}" STREQUAL "")
        _gentest_normalize_path_and_key(
            "${GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT}"
            "${CMAKE_CURRENT_BINARY_DIR}"
            _gentest_mock_aggregate_output_abs
            _gentest_mock_aggregate_output_key)
        file(RELATIVE_PATH
            _gentest_mock_aggregate_output_rel
            "${_gentest_output_root}"
            "${_gentest_mock_aggregate_output_abs}")
        if(_gentest_mock_aggregate_output_rel MATCHES "^\\.\\.([/\\\\]|$)" OR IS_ABSOLUTE "${_gentest_mock_aggregate_output_rel}")
            message(FATAL_ERROR
                "gentest_attach_codegen(${target}): MOCK_AGGREGATE_MODULE_OUTPUT must stay within OUTPUT_DIR for multi-config generators. "
                "Got '${_gentest_mock_aggregate_output_abs}' outside '${_gentest_output_root}'.")
        endif()
        set(GENTEST_MOCK_AGGREGATE_MODULE_OUTPUT
            "${_gentest_output_dir}/${_gentest_mock_aggregate_output_rel}")
    endif()

    set(_gentest_module_wrapper_outputs "")
    if(_gentest_mode STREQUAL "module_mock_provider")
        list(LENGTH _gentest_generated_sources _gentest_wrapper_count)
        if(_gentest_wrapper_count GREATER 0)
            math(EXPR _gentest_last_wrapper "${_gentest_wrapper_count} - 1")
            foreach(_idx RANGE 0 ${_gentest_last_wrapper})
                list(GET _gentest_module_names ${_idx} _gentest_module_name)
                if(NOT _gentest_module_name STREQUAL "__gentest_no_module__")
                    list(GET _gentest_generated_sources ${_idx} _gentest_module_wrapper_output)
                    list(APPEND _gentest_module_wrapper_outputs "${_gentest_module_wrapper_output}")
                endif()
            endforeach()
        endif()
    endif()

    set(_gentest_mock_registry "")
    set(_gentest_mock_impl "")
    set(_gentest_mock_registry_domain_outputs "")
    set(_gentest_mock_impl_domain_outputs "")
    if(NOT _gentest_mode STREQUAL "module_registration")
        set(_gentest_mock_registry "${_gentest_output_dir}/${_gentest_target_id}_mock_registry.hpp")
        # Generated mock provider sources include this implementation header.
        set(_gentest_mock_impl "${_gentest_output_dir}/${_gentest_target_id}_mock_impl.hpp")
        _gentest_make_mock_domain_output_path("${_gentest_mock_registry}" 0 "header" _gentest_mock_registry_header_domain)
        _gentest_make_mock_domain_output_path("${_gentest_mock_impl}" 0 "header" _gentest_mock_impl_header_domain)
        list(APPEND _gentest_mock_registry_domain_outputs "${_gentest_mock_registry_header_domain}")
        list(APPEND _gentest_mock_impl_domain_outputs "${_gentest_mock_impl_header_domain}")

        set(_gentest_mock_seen_modules "")
        set(_gentest_mock_domain_idx 1)
        foreach(_gentest_module_name IN LISTS _gentest_module_names)
            if(_gentest_module_name STREQUAL "__gentest_no_module__")
                continue()
            endif()
            list(FIND _gentest_mock_seen_modules "${_gentest_module_name}" _gentest_mock_seen_idx)
            if(NOT _gentest_mock_seen_idx EQUAL -1)
                continue()
            endif()
            list(APPEND _gentest_mock_seen_modules "${_gentest_module_name}")

            _gentest_make_mock_domain_output_path("${_gentest_mock_registry}" ${_gentest_mock_domain_idx} "${_gentest_module_name}"
                _gentest_mock_registry_domain)
            _gentest_make_mock_domain_output_path("${_gentest_mock_impl}" ${_gentest_mock_domain_idx} "${_gentest_module_name}"
                _gentest_mock_impl_domain)
            list(APPEND _gentest_mock_registry_domain_outputs "${_gentest_mock_registry_domain}")
            list(APPEND _gentest_mock_impl_domain_outputs "${_gentest_mock_impl_domain}")

            string(MD5 _gentest_module_key "${_gentest_module_name}")
            set(_gentest_mock_domain_registry_${_gentest_module_key} "${_gentest_mock_registry_domain}")
            set(_gentest_mock_domain_impl_${_gentest_module_key} "${_gentest_mock_impl_domain}")
            math(EXPR _gentest_mock_domain_idx "${_gentest_mock_domain_idx} + 1")
        endforeach()
    endif()
    set(_gentest_depfile "${_gentest_output_dir}/${_gentest_target_id}.gentest.d")
    set(_gentest_codegen_compdb_dir "")
    set(_gentest_config_compdb "")
    if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles")
        # Codegen reads this target's flags from compile_commands.json, which
        # these generators only write for targets that export their commands.
        # Do not rely on the consumer setting CMAKE_EXPORT_COMPILE_COMMANDS.
        set_property(TARGET ${target} PROPERTY EXPORT_COMPILE_COMMANDS ON)
    endif()
    if(CMAKE_GENERATOR MATCHES "Ninja|Makefiles" OR EXISTS "${CMAKE_BINARY_DIR}/compile_commands.json")
        _gentest_shared_compdb("${_gentest_codegen_target}" "${_gentest_codegen_executable}" _gentest_config_compdb)
        get_filename_component(_gentest_codegen_compdb_dir "${_gentest_config_compdb}" DIRECTORY)
    else()
        _gentest_append_synthetic_compile_context_args(_gentest_source_inspection_clang_args ${target})
    endif()
    if(NOT "${_gentest_codegen_compdb_dir}" STREQUAL "")
        # Generated scan wrappers do not necessarily have their own compile
        # database entry yet, so preserve the target dialect as a fallback.
        _gentest_append_cxx_standard_context_arg(_gentest_source_inspection_clang_args ${target})
    endif()

    _gentest_define_codegen_rules("${target}")

    if(_gentest_mode STREQUAL "module_registration")
        _gentest_attach_module_registration_sources(
            TARGET ${target}
            TARGET_ID ${_gentest_target_id}
            REGISTRATION_CPP ${_gentest_generated_sources}
            CODEGEN_OUTPUTS ${_gentest_codegen_target_depends} ${_gentest_import_objects})
    elseif(_gentest_mode STREQUAL "header_declaration")
        _gentest_attach_header_declaration_registration_sources(
            TARGET ${target}
            TARGET_ID ${_gentest_target_id}
            REGISTRATION_CPP ${_gentest_generated_sources}
            CODEGEN_OUTPUTS ${_gentest_codegen_target_depends})
    else()
        _gentest_attach_tu_wrapper_sources(
            TARGET ${target}
            TARGET_ID ${_gentest_target_id}
            REPLACED_TUS ${_gentest_tus}
            REPLACED_SOURCE_ENTRIES ${_gentest_tu_source_entries}
            WRAPPER_CPP ${_gentest_generated_sources}
            MODULE_NAMES ${_gentest_module_names}
            EXTRA_CPP ${_gentest_extra_cpp}
            CODEGEN_OUTPUTS ${_gentest_codegen_target_depends})
    endif()

    # Only explicit named-module mock provider targets publish module wrappers.
    if(_gentest_mode STREQUAL "module_mock_provider" AND _gentest_attach_discovers_mocks AND _gentest_module_wrapper_outputs)
        set(_gentest_explicit_mock_module_build_sources "")
        set(_gentest_explicit_mock_module_rel_sources "")
        list(LENGTH _gentest_generated_sources _gentest_wrapper_count)
        math(EXPR _gentest_last_wrapper_idx "${_gentest_wrapper_count} - 1")
        foreach(_gentest_idx RANGE 0 ${_gentest_last_wrapper_idx})
            list(GET _gentest_module_names ${_gentest_idx} _gentest_module_name)
            if(_gentest_module_name STREQUAL "__gentest_no_module__")
                continue()
            endif()
            list(GET _gentest_generated_sources ${_gentest_idx} _gentest_module_wrapper)
            list(APPEND _gentest_explicit_mock_module_build_sources "${_gentest_module_name}=${_gentest_module_wrapper}")
            file(RELATIVE_PATH _gentest_module_wrapper_rel "${_gentest_output_dir}" "${_gentest_module_wrapper}")
            list(APPEND _gentest_explicit_mock_module_rel_sources "${_gentest_module_name}=${_gentest_module_wrapper_rel}")
        endforeach()
        if(_gentest_explicit_mock_module_build_sources)
            _gentest_append_target_list_property(
                ${target}
                GENTEST_EXPLICIT_MOCK_MODULE_BUILD_SOURCES
                ${_gentest_explicit_mock_module_build_sources})
            _gentest_append_target_list_property(
                ${target}
                GENTEST_EXPLICIT_MOCK_MODULE_REL_SOURCES
                ${_gentest_explicit_mock_module_rel_sources})
            _gentest_append_target_export_property(${target} GENTEST_EXPLICIT_MOCK_MODULE_REL_SOURCES)
        endif()
    endif()

    if(_gentest_mock_registry AND _gentest_mock_impl)
        get_filename_component(_gentest_mock_dir "${_gentest_mock_registry}" DIRECTORY)
        include(GNUInstallDirs)
        target_include_directories(${target}
            PRIVATE
                "$<BUILD_INTERFACE:${_gentest_mock_dir}>"
                "$<INSTALL_INTERFACE:${CMAKE_INSTALL_INCLUDEDIR}>")

        get_filename_component(_gentest_mock_header_name "${_gentest_mock_registry}" NAME)
        get_filename_component(_gentest_mock_impl_name "${_gentest_mock_impl}" NAME)
        target_compile_definitions(${target} PRIVATE
            GENTEST_MOCK_REGISTRY_PATH=${_gentest_mock_header_name}
            GENTEST_MOCK_IMPL_PATH=${_gentest_mock_impl_name}
        )
    endif()
    if(_gentest_codegen_target)
        add_dependencies(${target} ${_gentest_codegen_target})
    endif()

    # Remember which files were on the target, to notice those added later. An
    # explicit SOURCES list may leave out files on purpose.
    set(_gentest_scans_target_files TRUE)
    if(GENTEST_SOURCES)
        set(_gentest_scans_target_files FALSE)
    else()
        _gentest_collect_target_scan_files(${target} "${GENTEST_FILE_SET}" _gentest_scan_files)
        set_property(TARGET ${target} PROPERTY GENTEST_CODEGEN_SCAN_FILES "${_gentest_scan_files}")
    endif()
    if(NOT CMAKE_CURRENT_SOURCE_DIR STREQUAL CMAKE_SOURCE_DIR)
        # The top-level directory does not see what find_package() imports here.
        cmake_language(EVAL CODE "cmake_language(DEFER CALL _gentest_order_codegen_after_linked_targets [[${target}]])")
    endif()
    cmake_language(EVAL CODE "cmake_language(DEFER DIRECTORY [[${CMAKE_SOURCE_DIR}]]
        CALL _gentest_finalize_codegen [[${target}]] ${_gentest_scans_target_files} [[${GENTEST_FILE_SET}]])")
endfunction()
