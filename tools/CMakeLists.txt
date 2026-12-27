if(${PROJECT_NAME}_INSTALL)
    include(GNUInstallDirs)
endif()

include("${CMAKE_CURRENT_LIST_DIR}/../cmake/GentestLlvmDependencyShims.cmake")
gentest_prepare_llvm_package_imports()

find_package(LLVM CONFIG REQUIRED)
find_package(Clang CONFIG REQUIRED)
gentest_require_llvm_package_minimum(LLVM 19)
gentest_require_llvm_package_minimum(Clang 19)

gentest_get_llvm_package_major(_gentest_llvm_major LLVM)
gentest_get_llvm_package_major(_gentest_clang_major Clang)
if(NOT _gentest_llvm_major STREQUAL _gentest_clang_major)
    message(FATAL_ERROR
        "gentest requires matching LLVM and Clang package majors; found LLVM ${_gentest_llvm_major}, Clang ${_gentest_clang_major}")
endif()

gentest_normalize_llvm_imported_configs(${LLVM_AVAILABLE_LIBS} ${CLANG_EXPORTED_TARGETS})

gentest_patch_llvm_missing_diaguids(LLVMDebugInfoPDB)

# Try to locate the monolithic libLLVM DSO for toolchains where clang-cpp
# does not propagate all transitive dependencies at link time.
set(_gentest_llvm_libdirs)
if(DEFINED LLVM_LIBRARY_DIRS)
    list(APPEND _gentest_llvm_libdirs ${LLVM_LIBRARY_DIRS})
endif()
if(DEFINED LLVM_LIBRARY_DIR)
    list(APPEND _gentest_llvm_libdirs ${LLVM_LIBRARY_DIR})
endif()
if(DEFINED GENTEST_LLVM_DETECTED_PREFIX)
    list(APPEND _gentest_llvm_libdirs "${GENTEST_LLVM_DETECTED_PREFIX}/lib")
endif()
list(REMOVE_DUPLICATES _gentest_llvm_libdirs)

set(_gentest_llvm_dso)
foreach(_dir IN LISTS _gentest_llvm_libdirs)
    if(EXISTS "${_dir}")
        # Prefer versioned lib first, then unversioned.
        file(GLOB _cands_ver
            LIST_DIRECTORIES FALSE
            "${_dir}/libLLVM-*.so*" "${_dir}/libLLVM-*.dylib")
        file(GLOB _cands_unver
            LIST_DIRECTORIES FALSE
            "${_dir}/libLLVM.so*" "${_dir}/libLLVM.dylib")
        list(APPEND _cands ${_cands_ver} ${_cands_unver})
        if(_cands)
            list(GET _cands 0 _gentest_llvm_dso)
            set(_gentest_llvm_dso_dir "${_dir}")
            break()
        endif()
    endif()
endforeach()

add_executable(gentest_codegen
    src/codegen_tool.cpp
    src/main.cpp
    src/parse_core.cpp
    src/parse.cpp
    src/declaration_merge.cpp
    src/discovery.cpp
    src/numeric_axes.cpp
    src/discovery_cache.cpp
    src/import_scan.cpp
    src/module_cache.cpp
    src/mock_discovery.cpp
    src/mock_manifest.cpp
    src/mock_type_printer.cpp
    src/validate.cpp
    src/emit.cpp
    src/render_mocks.cpp
    src/type_kind.cpp
    src/render.cpp
    src/tooling_support.cpp)

set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_FILTER_COMPDB TRUE)
set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_INCREMENTAL TRUE)
set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_PRUNE_REGISTRATIONS TRUE)
set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_CMAKE_MODULE_MAP TRUE)
set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_MODULE_OBJECT_DIR TRUE)
set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_SHARED_REGISTRATION TRUE)
set_property(TARGET gentest_codegen PROPERTY GENTEST_SUPPORTS_HEADER_REGISTRATION_OUTPUT TRUE)
target_compile_features(gentest_codegen PRIVATE cxx_std_20)
if(CMAKE_CXX_COMPILER_ID STREQUAL "MSVC")
    # LLVM's option-table macros require conforming variadic macro expansion.
    target_compile_options(gentest_codegen PRIVATE /Zc:preprocessor)
endif()

set(_gentest_codegen_default_thread_stack_size 0)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    # musl defaults worker threads to ~128 KiB, which is not enough for
    # module-heavy Clang Sema/template recursion. Request the 8 MiB stack
    # size Clang itself expects so Linux builds do not depend on libc defaults.
    set(_gentest_codegen_default_thread_stack_size 8388608)
endif()
set(GENTEST_CODEGEN_DEFAULT_THREAD_STACK_SIZE "${_gentest_codegen_default_thread_stack_size}" CACHE STRING
    "Default worker-thread stack size requested for gentest_codegen on Linux linkers (bytes); set 0 to keep the toolchain default")
unset(_gentest_codegen_default_thread_stack_size)

set(_gentest_codegen_build_rpaths "")
set(_gentest_codegen_install_rpaths "")

function(_gentest_append_codegen_runtime_rpath path_value)
    if("${path_value}" STREQUAL "")
        return()
    endif()
    get_filename_component(_gentest_runtime_abs "${path_value}" ABSOLUTE)
    if(EXISTS "${_gentest_runtime_abs}")
        list(APPEND _gentest_codegen_build_rpaths "${_gentest_runtime_abs}")
        list(APPEND _gentest_codegen_install_rpaths "${_gentest_runtime_abs}")
        list(REMOVE_DUPLICATES _gentest_codegen_build_rpaths)
        list(REMOVE_DUPLICATES _gentest_codegen_install_rpaths)
        set(_gentest_codegen_build_rpaths "${_gentest_codegen_build_rpaths}" PARENT_SCOPE)
        set(_gentest_codegen_install_rpaths "${_gentest_codegen_install_rpaths}" PARENT_SCOPE)
    endif()
endfunction()

if(WIN32)
    target_compile_definitions(gentest_codegen PRIVATE _SILENCE_CXX23_ALIGNED_UNION_DEPRECATION_WARNING)
endif()

if(WIN32 AND MSVC)
    # Prebuilt LLVM/Clang distributions typically ship with /MT and a release-mode STL.
    # When building gentest_codegen (which links against those libs) with MSVC, keep
    # the tool compatible even in Debug builds.
    set_property(TARGET gentest_codegen PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    target_compile_options(gentest_codegen PRIVATE /bigobj)
elseif(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang" AND NOT DEFINED CMAKE_MSVC_RUNTIME_LIBRARY)
    # Same for clang++ (GNU-style driver, MSVC ABI). A top-level gentest build
    # selects this CRT for its whole tree; as a subproject only the tool is
    # pinned, so the consumer's CRT is left alone.
    set_property(TARGET gentest_codegen PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

set(_gentest_use_libcxx FALSE)
if(DEFINED LLVM_TOOLS_BINARY_DIR)
    set(_gentest_llvm_config "${LLVM_TOOLS_BINARY_DIR}/llvm-config")
    if(EXISTS "${_gentest_llvm_config}")
        execute_process(COMMAND "${_gentest_llvm_config}" --cxxflags
            OUTPUT_VARIABLE _gentest_llvm_cxxflags
            ERROR_QUIET
            OUTPUT_STRIP_TRAILING_WHITESPACE)
        if(_gentest_llvm_cxxflags MATCHES "-stdlib=libc\\+\\+")
            set(_gentest_use_libcxx TRUE)
        endif()
        unset(_gentest_llvm_cxxflags)
    endif()
endif()

if(_gentest_use_libcxx AND NOT CMAKE_CXX_COMPILER_ID STREQUAL "Clang")
    set(_gentest_use_libcxx FALSE)
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux"
        AND NOT "${GENTEST_CODEGEN_DEFAULT_THREAD_STACK_SIZE}" STREQUAL ""
        AND NOT "${GENTEST_CODEGEN_DEFAULT_THREAD_STACK_SIZE}" STREQUAL "0")
    target_link_options(gentest_codegen PRIVATE
        "-Wl,-z,stack-size=${GENTEST_CODEGEN_DEFAULT_THREAD_STACK_SIZE}")
endif()

if(_gentest_use_libcxx)
    target_compile_options(gentest_codegen PRIVATE "-stdlib=libc++")
    target_link_options(gentest_codegen PRIVATE "-stdlib=libc++")
    if(APPLE)
        target_compile_options(gentest_codegen PRIVATE "-Wno-deprecated-declarations")
    endif()

    # For LLVM 21+, explicitly link LLVM's libc++ to avoid ABI issues with system libc++
    if(APPLE AND DEFINED _gentest_llvm_libdirs)
        foreach(_dir IN LISTS _gentest_llvm_libdirs)
            if(EXISTS "${_dir}/c++/libc++.dylib")
                set(_gentest_codegen_explicit_libcxx "${_dir}/c++/libc++.dylib")
                message(STATUS "gentest: explicitly linking LLVM libc++: ${_dir}/c++/libc++.dylib")
                break()
            endif()
        endforeach()
    endif()
endif()

set(_gentest_fmt_target fmt::fmt)
if(_gentest_use_libcxx OR WIN32)
    set(_gentest_fmt_target fmt::fmt-header-only)
endif()

add_library(gentest_codegen_headers INTERFACE)
add_library(gentest_codegen_log_support INTERFACE)
add_library(gentest_codegen_support INTERFACE)
target_link_libraries(gentest_codegen_support INTERFACE gentest_codegen_headers)
target_link_libraries(gentest_codegen_log_support INTERFACE gentest_codegen_support)
target_link_libraries(gentest_codegen PRIVATE gentest_codegen_support)

if(WIN32 AND MSVC)
    target_compile_options(gentest_codegen_support INTERFACE /wd4805 /wd4291)
    target_compile_definitions(gentest_codegen_support INTERFACE _ITERATOR_DEBUG_LEVEL=0 _HAS_ITERATOR_DEBUGGING=0)
    target_compile_definitions(gentest_codegen_log_support INTERFACE _ITERATOR_DEBUG_LEVEL=0 _HAS_ITERATOR_DEBUGGING=0)
elseif(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    # A top-level gentest build already defines these for its whole tree.
    target_compile_definitions(gentest_codegen_support INTERFACE _ITERATOR_DEBUG_LEVEL=0 _HAS_ITERATOR_DEBUGGING=0)
    target_compile_definitions(gentest_codegen_log_support INTERFACE _ITERATOR_DEBUG_LEVEL=0 _HAS_ITERATOR_DEBUGGING=0)
endif()

if(DEFINED _gentest_codegen_explicit_libcxx AND NOT "${_gentest_codegen_explicit_libcxx}" STREQUAL "")
    target_link_libraries(gentest_codegen_log_support INTERFACE "${_gentest_codegen_explicit_libcxx}")
    target_link_libraries(gentest_codegen_support INTERFACE "${_gentest_codegen_explicit_libcxx}")
endif()

set(_gentest_codegen_support_includes "")
if(DEFINED LLVM_INCLUDE_DIRS AND NOT "${LLVM_INCLUDE_DIRS}" STREQUAL "")
    list(APPEND _gentest_codegen_support_includes ${LLVM_INCLUDE_DIRS})
endif()
if(DEFINED LLVM_MAIN_INCLUDE_DIR AND NOT "${LLVM_MAIN_INCLUDE_DIR}" STREQUAL "")
    list(APPEND _gentest_codegen_support_includes ${LLVM_MAIN_INCLUDE_DIR})
endif()
if(DEFINED LLVM_INCLUDE_DIR AND NOT "${LLVM_INCLUDE_DIR}" STREQUAL "")
    list(APPEND _gentest_codegen_support_includes ${LLVM_INCLUDE_DIR})
endif()
if(DEFINED CLANG_INCLUDE_DIRS AND NOT "${CLANG_INCLUDE_DIRS}" STREQUAL "")
    list(APPEND _gentest_codegen_support_includes ${CLANG_INCLUDE_DIRS})
endif()
if(DEFINED CLANG_INCLUDE_DIR AND NOT "${CLANG_INCLUDE_DIR}" STREQUAL "")
    list(APPEND _gentest_codegen_support_includes ${CLANG_INCLUDE_DIR})
endif()

if(TARGET clangTooling)
    get_target_property(_gentest_clang_includes clangTooling INTERFACE_INCLUDE_DIRECTORIES)
    if(_gentest_clang_includes)
        list(APPEND _gentest_codegen_support_includes ${_gentest_clang_includes})
    endif()
endif()

list(REMOVE_DUPLICATES _gentest_codegen_support_includes)
if(_gentest_codegen_support_includes)
    target_include_directories(gentest_codegen_headers SYSTEM INTERFACE ${_gentest_codegen_support_includes})
endif()
target_include_directories(gentest_codegen PRIVATE "${PROJECT_SOURCE_DIR}/include")

if(LLVM_ENABLE_RTTI)
    target_compile_definitions(gentest_codegen_headers INTERFACE LLVM_ENABLE_RTTI)
else()
    if(MSVC)
        # MSVC/clang-cl frontend
        target_compile_options(gentest_codegen_headers INTERFACE /GR-)
    else()
        target_compile_options(gentest_codegen_headers INTERFACE -fno-rtti)
    endif()
endif()

# Registering compiler target prefixes needs the configured targets' Info libraries in component builds.
if(LLVM_LINK_LLVM_DYLIB AND TARGET LLVM)
    set(_gentest_llvm_support LLVM)
else()
    llvm_map_components_to_libnames(_gentest_llvm_support Support AllTargetsInfos)
endif()

# LLVM 23 moved USR generation out of clangIndex into its own component.
# Retain clangIndex below for the rest of the indexing API and add the new
# component only when the installed Clang package exports it.
set(_gentest_clang_usr_library)
if(TARGET clangUnifiedSymbolResolution)
    set(_gentest_clang_usr_library clangUnifiedSymbolResolution)
endif()

# Prefer monolithic clang-cpp when available (more stable across LLVM versions),
# otherwise fall back to per-component linking.
if(TARGET clang-cpp)
    # Some distro builds of clang-cpp still require the monolithic LLVM DSO.
    # Packages without a monolithic library provide the required LLVM components.
    target_link_libraries(gentest_codegen_support INTERFACE clang-cpp ${_gentest_clang_usr_library} ${_gentest_fmt_target})
    # If we discovered a monolithic libLLVM DSO, link it to satisfy LLVMSupport
    # RTTI/vtables required by our TU and by clang-cpp on some platforms.
    if(_gentest_llvm_dso)
        message(STATUS "gentest: linking LLVM DSO: ${_gentest_llvm_dso}")
        target_link_libraries(gentest_codegen_support INTERFACE "${_gentest_llvm_dso}")
        # Ensure runtime can locate the DSO without LD_LIBRARY_PATH tweaks.
        if(UNIX)
            set_property(TARGET gentest_codegen APPEND PROPERTY BUILD_RPATH "${_gentest_llvm_dso_dir}")
            _gentest_append_codegen_runtime_rpath("${_gentest_llvm_dso_dir}")
        endif()
    else()
        target_link_libraries(gentest_codegen_support INTERFACE ${_gentest_llvm_support})
    endif()

    get_target_property(_gentest_clang_cpp_imported_configs clang-cpp IMPORTED_CONFIGURATIONS)
    set(_gentest_clang_cpp_locations "")
    if(_gentest_clang_cpp_imported_configs)
        foreach(_cfg IN LISTS _gentest_clang_cpp_imported_configs)
            get_target_property(_gentest_clang_cpp_loc clang-cpp "IMPORTED_LOCATION_${_cfg}")
            if(_gentest_clang_cpp_loc)
                list(APPEND _gentest_clang_cpp_locations "${_gentest_clang_cpp_loc}")
            endif()
        endforeach()
    endif()
    get_target_property(_gentest_clang_cpp_default_loc clang-cpp IMPORTED_LOCATION)
    if(_gentest_clang_cpp_default_loc)
        list(APPEND _gentest_clang_cpp_locations "${_gentest_clang_cpp_default_loc}")
    endif()
    list(REMOVE_DUPLICATES _gentest_clang_cpp_locations)
    foreach(_gentest_clang_cpp_loc IN LISTS _gentest_clang_cpp_locations)
        get_filename_component(_gentest_clang_cpp_dir "${_gentest_clang_cpp_loc}" DIRECTORY)
        _gentest_append_codegen_runtime_rpath("${_gentest_clang_cpp_dir}")
    endforeach()
    unset(_gentest_clang_cpp_locations)
    unset(_gentest_clang_cpp_imported_configs)
    unset(_gentest_clang_cpp_default_loc)
    unset(_gentest_clang_cpp_loc)
    unset(_gentest_clang_cpp_dir)
else()
    set(_gentest_clang_libs
        clangTooling
        clangAST
        clangASTMatchers
        clangBasic
        clangFrontend
        clangIndex
        ${_gentest_clang_usr_library}
        clangLex
        clangParse
        clangSema)
    target_link_libraries(gentest_codegen_support
        INTERFACE
            ${_gentest_clang_libs}
            ${_gentest_llvm_support}
            ${_gentest_fmt_target})
endif()

if(UNIX AND _gentest_codegen_build_rpaths)
    set_property(TARGET gentest_codegen APPEND PROPERTY BUILD_RPATH "${_gentest_codegen_build_rpaths}")
endif()

if(CMAKE_SYSTEM_NAME STREQUAL "Linux" AND ${PROJECT_NAME}_INSTALL)
    get_target_property(_gentest_fmt_type ${_gentest_fmt_target} TYPE)
    get_target_property(_gentest_fmt_libdir ${_gentest_fmt_target} GENTEST_FMT_INSTALL_LIBDIR)
    if(_gentest_fmt_type STREQUAL "SHARED_LIBRARY" AND _gentest_fmt_libdir)
        # Relative install destinations move together when the SDK is relocated.
        if(IS_ABSOLUTE "${_gentest_fmt_libdir}")
            list(PREPEND _gentest_codegen_install_rpaths "${_gentest_fmt_libdir}")
        else()
            cmake_path(ABSOLUTE_PATH _gentest_fmt_libdir BASE_DIRECTORY "${CMAKE_INSTALL_PREFIX}" NORMALIZE)
            file(RELATIVE_PATH _gentest_fmt_rel "${CMAKE_INSTALL_FULL_BINDIR}" "${_gentest_fmt_libdir}")
            list(PREPEND _gentest_codegen_install_rpaths "$ORIGIN/${_gentest_fmt_rel}")
        endif()
    endif()
endif()

if(UNIX AND ${PROJECT_NAME}_INSTALL AND _gentest_codegen_install_rpaths)
    set_property(TARGET gentest_codegen APPEND PROPERTY INSTALL_RPATH "${_gentest_codegen_install_rpaths}")
endif()

set_property(TARGET gentest_codegen PROPERTY SPDX_LICENSE "${gentest_SPDX_LICENSE}")

# Toggle for template attribute validation (default ON)
option(GENTEST_ENABLE_TEMPLATE_VALIDATION "Enable template attribute validation in generator" ON)
if(NOT GENTEST_ENABLE_TEMPLATE_VALIDATION)
    target_compile_definitions(gentest_codegen PRIVATE GENTEST_DISABLE_TEMPLATE_VALIDATION)
endif()

if(${PROJECT_NAME}_INSTALL)
    install(TARGETS gentest_codegen
        EXPORT gentest-tools
        RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR}
        COMPONENT Development)

    if(GENTEST_ENABLE_SBOM)
        # The host tool's SBOM follows private links through these interface targets.
        install(TARGETS gentest_codegen_support gentest_codegen_headers EXPORT gentest-tools)
        set_property(TARGET gentest_codegen_support gentest_codegen_headers PROPERTY SPDX_LICENSE "${gentest_SPDX_LICENSE}")
    endif()
endif()

unset(_gentest_llvm_support)
unset(_gentest_clang_usr_library)
unset(_gentest_clang_includes)
unset(_gentest_clang_libs)
unset(_gentest_llvm_libdirs)
unset(_gentest_llvm_dso)
unset(_gentest_llvm_dso_dir)
unset(_gentest_codegen_build_rpaths)
unset(_gentest_codegen_install_rpaths)
unset(_gentest_fmt_target)
