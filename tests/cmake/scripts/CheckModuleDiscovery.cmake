include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")

gentest_resolve_clang_fixture_compilers(_clang _clangxx)
gentest_find_clang_scan_deps(_scan_deps "${_clangxx}")
if(NOT _clangxx OR NOT _scan_deps)
  gentest_skip_test("Module discovery requires Clang and clang-scan-deps")
  return()
endif()

set(_dir "${BUILD_ROOT}/module_discovery")
set(_out "${_dir}/generated")
set(_provider "${_dir}/gentest.cppm")
file(REMOVE_RECURSE "${_dir}")
file(MAKE_DIRECTORY "${_out}")

# Count real scanner calls, including the batch for the two authored interfaces.
gentest_fixture_quote_posix_shell_arg(_scanner "${_scan_deps}")
gentest_fixture_quote_posix_shell_arg(_count "${_dir}/calls")
file(WRITE "${_dir}/scan" "#!/bin/sh\necho scan >>${_count}\nexec ${_scanner} \"$@\"\n")
file(CHMOD "${_dir}/scan" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
file(WRITE "${_dir}/first.h" "#define VALUE 11\n")
file(WRITE "${_dir}/second.h" "#define VALUE 22\n")
file(WRITE "${_provider}" [=[
module;
#if SECOND
#include "second.h"
#else
#include "first.h"
#endif
export module gentest;
export constexpr int value = VALUE;
]=])

function(write_case name expected)
  file(WRITE "${_dir}/${name}.cppm" "export module ${name};
import gentest;
export namespace ${name} {
[[gentest::test]] void verify${expected}() { static_assert(value == ${expected}); }
}
")
endfunction()

function(check_scan second calls)
  file(WRITE "${_dir}/calls" "")
  foreach(_name IN ITEMS left right)
    set(_flag 0)
    if(_name STREQUAL "right")
      set(_flag "${second}")
    endif()
    gentest_fixture_make_compdb_entry(_${_name} DIRECTORY "${_dir}" FILE "${_dir}/${_name}.cppm"
      ARGUMENTS "${_clangxx}" -std=c++20 "-DSECOND=${_flag}" -c "${_dir}/${_name}.cppm")
  endforeach()
  gentest_fixture_write_compdb("${_dir}/compile_commands.json" "${_left}" "${_right}")
  gentest_check_run_or_fail(
    COMMAND "${CMAKE_COMMAND}" -E env GENTEST_CODEGEN_LOG_CACHE=1 "${PROG}" ${_options}
      --compdb "${_dir}" "--external-module-source=gentest=${_provider}" --clang-scan-deps "${_dir}/scan"
      --host-clang "${_clangxx}" --tu-out-dir "${_out}" --jobs=2
      --tu-header-output "${_out}/left.gentest.h" --tu-header-output "${_out}/right.gentest.h"
      --module-registration-output "${_out}/tu_0000_left.registration.gentest.cpp"
      --module-registration-output "${_out}/tu_0001_right.registration.gentest.cpp"
      --artifact-manifest "${_out}/manifest.json" --depfile "${_out}/deps.d"
      --source-root "${_dir}" "${_dir}/left.cppm" "${_dir}/right.cppm" -- -Wno-unknown-attributes
    WORKING_DIRECTORY "${_dir}" OUTPUT_VARIABLE _log)
  file(STRINGS "${_dir}/calls" _scans)
  list(LENGTH _scans _count)
  if(NOT _count EQUAL calls)
    message(FATAL_ERROR "Expected ${calls} scanner calls, got ${_count}.\n${_log}")
  endif()
  file(READ "${_out}/deps.d" _deps)
  if(NOT _deps MATCHES "first[.]h" OR (second AND NOT _deps MATCHES "second[.]h") OR
     (NOT second AND _deps MATCHES "second[.]h"))
    message(FATAL_ERROR "Incorrect provider dependencies: ${_deps}")
  endif()
  set(_result "${_log}" PARENT_SCOPE)
endfunction()

# Borrowed provider commands must agree on flags, not just the provider path.
write_case(left 11)
write_case(right 11)
check_scan(0 2)
write_case(right 22)
check_scan(1 3)
write_case(right 11)
check_scan(0 2)
