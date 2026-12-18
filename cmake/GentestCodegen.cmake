include_guard(GLOBAL)

# A configure has one owner of the public helper functions. Watching the
# directory assignment also protects against older installed helpers, which
# have no origin guard and load before their target-existence checks.
get_property(_gentest_codegen_origin GLOBAL PROPERTY gentest_codegen_cmake_directory)
if(NOT _gentest_codegen_origin)
    if(COMMAND gentest_attach_codegen)
        message(FATAL_ERROR
            "gentest: conflicting CMake helpers: an earlier Gentest copy already defined gentest_attach_codegen. "
            "Use one Gentest source tree or installation per configure.")
    endif()
    file(REAL_PATH "${CMAKE_CURRENT_LIST_DIR}" _gentest_codegen_origin)
    set_property(GLOBAL PROPERTY gentest_codegen_cmake_directory "${_gentest_codegen_origin}")

    function(_gentest_check_codegen_cmake_directory directory)
        file(REAL_PATH "${directory}" _incoming_directory)
        get_property(_selected_directory GLOBAL PROPERTY gentest_codegen_cmake_directory)
        if(NOT _incoming_directory STREQUAL _selected_directory)
            message(FATAL_ERROR
                "gentest: conflicting CMake helpers from '${_incoming_directory}'; "
                "helpers from '${_selected_directory}' are already selected. "
                "Use one Gentest source tree or installation per configure. "
                "When sharing source Gentest with nested dependencies, provide a source-package redirect in the parent "
                "(for example FetchContent OVERRIDE_FIND_PACKAGE) instead of loading a separate installation.")
        endif()
    endfunction()

    function(_gentest_watch_codegen_cmake_directory variable access value list_file stack)
        if(access MATCHES "MODIFIED_ACCESS$")
            _gentest_check_codegen_cmake_directory("${value}")
        endif()
    endfunction()

    variable_watch(_GENTEST_CODEGEN_CMAKE_DIR _gentest_watch_codegen_cmake_directory)
endif()

_gentest_check_codegen_cmake_directory("${CMAKE_CURRENT_LIST_DIR}")
set(_GENTEST_CODEGEN_CMAKE_DIR "${CMAKE_CURRENT_LIST_DIR}")

if(NOT DEFINED GENTEST_CODEGEN_EXECUTABLE)
    set(GENTEST_CODEGEN_EXECUTABLE "" CACHE FILEPATH
        "Path to a host-built gentest_codegen executable used when the in-tree gentest_codegen target is unavailable (e.g. cross-compiling).")
endif()

if(NOT DEFINED GENTEST_CODEGEN_TARGET)
    set(GENTEST_CODEGEN_TARGET "" CACHE STRING
        "CMake target that resolves to a runnable host gentest_codegen (alternative to GENTEST_CODEGEN_EXECUTABLE; cross builds require an imported executable target).")
endif()

if(NOT DEFINED GENTEST_SUPERVISE_EXECUTABLE)
    set(GENTEST_SUPERVISE_EXECUTABLE "" CACHE FILEPATH
        "Path to a host-built gentest_supervise executable for discovered death tests.")
endif()

set(_gentest_default_warnings "-Wno-unknown-attributes;-Wno-attributes;-Wno-unknown-warning-option")
set_property(GLOBAL PROPERTY gentest_default_warnings "${_gentest_default_warnings}")
if(NOT DEFINED GENTEST_CODEGEN_DEFAULT_CLANG_ARGS)
    set(GENTEST_CODEGEN_DEFAULT_CLANG_ARGS "${_gentest_default_warnings}" CACHE STRING
        "Default extra clang arguments for gentest_codegen. Set empty to disable.")
endif()

set(_gentest_share_modules_default OFF)
if(CMAKE_HOST_SYSTEM_NAME STREQUAL "Linux")
    set(_gentest_share_modules_default ON)
endif()
option(GENTEST_CODEGEN_SHARE_MODULES "Share the installed gentest module with discovery on native Linux or Windows Clang builds"
    ${_gentest_share_modules_default})
option(GENTEST_CODEGEN_REUSE_MODULES "Reuse the precompiled gentest module across registration runs on Linux" OFF)
option(GENTEST_CODEGEN_INCREMENTAL "Reuse unchanged discovery results for multi-file header registration" ON)

# CMake can schedule several gentest_codegen custom commands concurrently.  A
# process-local auto setting would make every one of those commands consume all
# hardware threads, which is especially expensive on CI.  Keep the direct
# tool's AUTO behaviour available via 0, but use a conservative CMake default.
set(_gentest_codegen_jobs_help
    "Worker threads per CMake-invoked gentest_codegen process (0 or AUTO = auto).")
if(NOT DEFINED GENTEST_CODEGEN_JOBS)
    if(DEFINED ENV{GENTEST_CODEGEN_JOBS} AND NOT "$ENV{GENTEST_CODEGEN_JOBS}" STREQUAL "")
        set(_gentest_codegen_jobs_default "$ENV{GENTEST_CODEGEN_JOBS}")
    else()
        set(_gentest_codegen_jobs_default "1")
    endif()
    set(GENTEST_CODEGEN_JOBS "${_gentest_codegen_jobs_default}" CACHE STRING
        "${_gentest_codegen_jobs_help}")
    unset(_gentest_codegen_jobs_default)
endif()
string(TOUPPER "${GENTEST_CODEGEN_JOBS}" _gentest_codegen_jobs_upper)
if(_gentest_codegen_jobs_upper STREQUAL "AUTO")
    set(GENTEST_CODEGEN_JOBS "0" CACHE STRING "${_gentest_codegen_jobs_help}" FORCE)
endif()
unset(_gentest_codegen_jobs_upper)
unset(_gentest_codegen_jobs_help)
if(NOT GENTEST_CODEGEN_JOBS MATCHES "^[0-9]+$")
    message(FATAL_ERROR "GENTEST_CODEGEN_JOBS must be a non-negative integer or AUTO (got '${GENTEST_CODEGEN_JOBS}')")
endif()

if(NOT DEFINED GENTEST_CODEGEN_CLANG_SCAN_DEPS)
    set(GENTEST_CODEGEN_CLANG_SCAN_DEPS "" CACHE STRING
        "Host clang-scan-deps executable override for named-module codegen (normally discovered automatically).")
endif()

if(NOT DEFINED GENTEST_CODEGEN_HOST_CLANG)
    set(GENTEST_CODEGEN_HOST_CLANG "" CACHE FILEPATH
        "Optional path to the host Clang executable used by gentest_codegen for Clang-only operations.")
endif()


include("${_GENTEST_CODEGEN_CMAKE_DIR}/gentest/CodegenToolchain.cmake")
include("${_GENTEST_CODEGEN_CMAKE_DIR}/gentest/ScanDeps.cmake")
include("${_GENTEST_CODEGEN_CMAKE_DIR}/gentest/MockBackends.cmake")
include("${_GENTEST_CODEGEN_CMAKE_DIR}/gentest/TuMode.cmake")
include("${_GENTEST_CODEGEN_CMAKE_DIR}/gentest/ExplicitMocks.cmake")
include("${_GENTEST_CODEGEN_CMAKE_DIR}/gentest/DiscoverTests.cmake")
