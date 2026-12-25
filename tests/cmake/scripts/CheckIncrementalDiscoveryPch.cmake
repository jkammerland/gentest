include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")

# PCH files must be produced by a Clang compatible with the generator's frontend.
gentest_check_run_or_fail(COMMAND "${PROG}" --version OUTPUT_VARIABLE _version)
if(NOT _version MATCHES "LLVM version ([0-9]+)")
  message(FATAL_ERROR "Could not identify the generator's LLVM version.\n${_version}")
endif()
set(_major "${CMAKE_MATCH_1}")
get_filename_component(_host_bin "${GENTEST_CODEGEN_HOST_CLANG}" DIRECTORY)
get_filename_component(_compiler_bin "${CXX_COMPILER}" DIRECTORY)
find_program(_clangxx NAMES "clang++-${_major}" clang++ NAMES_PER_DIR
  HINTS "${LLVM_DIR}/../../../bin" "${Clang_DIR}/../../../bin" "${_host_bin}" "${_compiler_bin}")
gentest_clang_major_version(_clang_major "${_clangxx}")
if(NOT _clang_major STREQUAL _major)
  gentest_skip_test("PCH discovery requires clang++ matching LLVM ${_major}")
  return()
endif()

set(_src "${BUILD_ROOT}/pch")
set(_out "${_src}/gen")
gentest_remove_fixture_path("${_src}")
file(MAKE_DIRECTORY "${_src}")
file(WRITE "${_src}/cases.hpp" [=[
#if VARIANT == 1
[[gentest::test("before")]] void active();
#elif VARIANT == 2
[[gentest::test("after")]] void active();
#else
#error Expected a definition from the precompiled header
#endif
]=])
file(WRITE "${_src}/other.hpp" "[[gentest::test]] void stable();\n")
foreach(_name IN ITEMS cases other)
  file(WRITE "${_src}/${_name}.cpp" "#include \"${_name}.hpp\"\n")
endforeach()

# Keep both sources and the PCH path fixed while changing only the PCH contents.
set(ENV{GENTEST_CODEGEN_LOG_CACHE} 1)
set(_scan "${PROG}" --incremental --host-clang "${_clangxx}" --source-root "${_src}" --tu-out-dir "${_out}"
  --header-registration-output "${_out}/cases.cpp" --header-registration-output "${_out}/other.cpp"
  --scan-slot-kind authored-tu --scan-slot-kind authored-tu --compile-context-id first --compile-context-id second
  --artifact-manifest "${_out}/manifest.json" "${_src}/cases.cpp" "${_src}/other.cpp"
  -- -std=c++20 -Wno-unknown-attributes)

# A target can also pass a PCH that the project builds itself. That option comes
# from the recorded compile command.
set(_recorded_commands "")
foreach(_name IN ITEMS cases other)
  gentest_fixture_make_compdb_entry(_entry DIRECTORY "${_src}" FILE "${_src}/${_name}.cpp"
    ARGUMENTS "${_clangxx}" -std=c++20 -Xclang -include-pch -Xclang "${_src}/config.pch" -c "${_src}/${_name}.cpp")
  list(APPEND _recorded_commands "${_entry}")
endforeach()
gentest_fixture_write_compdb("${_src}/compile_commands.json" ${_recorded_commands})
set(_scan_recorded ${_scan})
list(INSERT _scan_recorded 1 --compdb "${_src}")

function(_scan_pch variant expected stale)
  file(WRITE "${_src}/config.hpp" "#define VARIANT ${variant}\n")
  gentest_check_run_or_fail(
    COMMAND "${_clangxx}" -std=c++20 -x c++-header "${_src}/config.hpp" -o "${_src}/config.pch")
  set(_with_argument ${_scan} -include-pch "${_src}/config.pch")
  foreach(_command IN ITEMS _with_argument _scan_recorded)
    file(REMOVE "${_out}/cases.cpp")
    gentest_check_run_or_fail(COMMAND ${${_command}} OUTPUT_VARIABLE _log)
    if(_log MATCHES "discovery hit for" OR EXISTS "${_out}/.gentest-discovery")
      message(FATAL_ERROR "Discovery must bypass caching when consuming a precompiled header.\n${_log}")
    endif()

    file(READ "${_out}/cases.cpp" _generated)
    if(NOT _generated MATCHES "name = \"${expected}\"" OR _generated MATCHES "name = \"${stale}\"")
      message(FATAL_ERROR "Expected only the case selected by PCH variant ${variant}.\n${_generated}")
    endif()
  endforeach()
endfunction()

_scan_pch(1 before after)
_scan_pch(2 after before)

# Verify the same inputs are cacheable with an ordinary forced include.
gentest_check_run_or_fail(COMMAND ${_scan} -include "${_src}/config.hpp")
gentest_check_run_or_fail(COMMAND ${_scan} -include "${_src}/config.hpp" OUTPUT_VARIABLE _warm)
if(NOT _warm MATCHES "discovery hit for '[^']*cases[.]cpp'" OR NOT _warm MATCHES "discovery hit for '[^']*other[.]cpp'")
  message(FATAL_ERROR "Expected cached results for both header inputs.\n${_warm}")
endif()
