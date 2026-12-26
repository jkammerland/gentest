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
      ARGUMENTS "${_clangxx}" -std=c++20 "-DSECOND=${_flag}" ${_module_flags} -c "${_dir}/${_name}.cppm")
  endforeach()
  gentest_fixture_write_compdb("${_dir}/compile_commands.json" "${_left}" "${_right}")
  set(_command "${CMAKE_COMMAND}" -E env GENTEST_CODEGEN_LOG_CACHE=1 "${PROG}" ${_options}
      --compdb "${_dir}" "--external-module-source=gentest=${_provider}" --clang-scan-deps "${_dir}/scan"
      --host-clang "${_clangxx}" --tu-out-dir "${_out}" --jobs=2
      --tu-header-output "${_out}/left.gentest.h" --tu-header-output "${_out}/right.gentest.h"
      --module-registration-output "${_out}/tu_0000_left.registration.gentest.cpp"
      --module-registration-output "${_out}/tu_0001_right.registration.gentest.cpp"
      --artifact-manifest "${_out}/manifest.json" --depfile "${_out}/deps.d"
      --source-root "${_dir}" "${_dir}/left.cppm" "${_dir}/right.cppm" -- -Wno-unknown-attributes)
  if(_expect_error)
    execute_process(COMMAND ${_command} WORKING_DIRECTORY "${_dir}" RESULT_VARIABLE _rc ERROR_VARIABLE _err)
    if(_rc EQUAL 0 OR NOT _err MATCHES "${_expect_error}")
      message(FATAL_ERROR "Expected ${_expect_error} to fail discovery.\n${_err}")
    endif()
    return()
  endif()
  gentest_check_run_or_fail(COMMAND ${_command}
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

# Reuse only results for unchanged consumers of the same compiled provider.
set(_options --reuse-modules --discover-mocks --mock-manifest-output "${_out}/mocks.json")
function(check_discovery left right)
  check_scan(0 2)
  foreach(_name IN ITEMS left right)
    if(NOT _result MATCHES "discovery ${${_name}} for '[^']*/${_name}[.]cppm'")
      message(FATAL_ERROR "Expected ${_name} ${${_name}}.\n${_result}")
    endif()
  endforeach()
endfunction()

check_discovery(miss miss)
# Ninja writes module maps after initial discovery. The new output path is not a semantic input.
set(_module_flags "-fmodule-output=${_dir}/provider.pcm")
check_discovery(hit hit)
file(READ "${_out}/left.gentest.h" _original)
file(WRITE "${_dir}/right.cppm" [=[
module;
#if __has_include("optional.h")
#include "optional.h"
#endif
export module right;
import gentest;
export namespace right {
#ifdef EXTRA
[[gentest::test]] void extra() {}
#endif
[[gentest::test]] void changed() {}
}
]=])
check_discovery(hit miss)
check_discovery(hit hit)
file(WRITE "${_dir}/optional.h" "#define EXTRA\n")
check_discovery(hit miss)
check_discovery(hit hit)
file(READ "${_out}/right.gentest.h" _added)
file(READ "${_out}/deps.d" _deps)
if(NOT _added MATCHES "right::extra" OR _added MATCHES "verify11" OR NOT _deps MATCHES "optional[.]h")
  message(FATAL_ERROR "A cached registration lost the new case or its dependency")
endif()
file(REMOVE "${_dir}/optional.h")
check_discovery(hit miss)
file(READ "${_out}/right.gentest.h" _removed)
file(READ "${_out}/deps.d" _deps)
if(_removed MATCHES "right::extra" OR _deps MATCHES "optional[.]h")
  message(FATAL_ERROR "Removed case or dependency survived rediscovery")
endif()

# A provider edit invalidates both consumers, even when neither imports the changed header directly.
file(APPEND "${_dir}/first.h" "#define NEW_PROVIDER_VERSION 1\n")
check_discovery(miss miss)
check_discovery(hit hit)
file(APPEND "${_out}/.gentest-discovery/0.bin" "corrupt")
check_discovery(miss hit)
file(REMOVE "${_out}/tu_0001_right.registration.gentest.cpp")
check_discovery(hit miss)
file(READ "${_out}/left.gentest.h" _restored)
if(NOT _restored STREQUAL _original)
  message(FATAL_ERROR "Recovered registration differs from the original")
endif()

# A failed parse must not publish the erroneous input or hide errors on the next run.
file(READ "${_dir}/right.cppm" _valid)
file(APPEND "${_dir}/right.cppm" "static_assert(false, \"broken consumer\");\n")
set(_expect_error "broken consumer")
check_scan(0 2)
check_scan(0 2)
unset(_expect_error)
file(WRITE "${_dir}/right.cppm" "${_valid}")
check_discovery(hit hit)

# Warnings must remain visible on every run.
file(APPEND "${_dir}/right.cppm" "
[[deprecated]] inline constexpr int previous = 1;
inline constexpr int warning = previous;
")
foreach(_attempt RANGE 1 2)
  check_scan(0 2)
  if(NOT _result MATCHES "deprecated" OR _result MATCHES "discovery hit for '[^']*/right[.]cppm'")
    message(FATAL_ERROR "A cache hit suppressed diagnostics.\n${_result}")
  endif()
endforeach()
# An editor can start the interface with a byte order mark, and attributes can
# follow the module name.
string(ASCII 239 187 191 _bom)
file(WRITE "${_dir}/right.cppm" "${_bom}export module right [[example::note(\"use left\")]];
import gentest;
export namespace right {
[[gentest::test]] void marked() {}
}
")
check_scan(0 2)
file(READ "${_out}/right.gentest.h" _marked)
if(NOT _marked MATCHES "right::marked")
  message(FATAL_ERROR "A byte order mark hid the case\n${_marked}")
endif()

# A module wrapper starts with the mark as well: nothing may precede it.
file(WRITE "${_dir}/wrapped.cppm" "${_bom}export module wrapped;\nexport namespace wrapped {\n[[gentest::test]] void marked() {}\n}\n")
gentest_fixture_make_compdb_entry(_wrapped DIRECTORY "${_dir}" FILE "${_dir}/wrapped.cppm"
  ARGUMENTS "${_clangxx}" -std=c++20 -c "${_dir}/wrapped.cppm")
gentest_fixture_write_compdb("${_dir}/compile_commands.json" "${_wrapped}")
gentest_check_run_or_fail(
  COMMAND "${PROG}" --compdb "${_dir}" --clang-scan-deps "${_scan_deps}" --host-clang "${_clangxx}" --tu-out-dir "${_out}"
    --module-wrapper-output "${_out}/wrapped.cppm" --tu-header-output "${_out}/wrapped.gentest.h" --artifact-manifest "${_out}/wrapped.json"
    "${_dir}/wrapped.cppm" -- -Wno-unknown-attributes
  WORKING_DIRECTORY "${_dir}")
file(READ "${_out}/wrapped.cppm" _wrapper)
string(FIND "${_wrapper}" "${_bom}module;" _first)
string(FIND "${_wrapper}" "${_bom}" _last REVERSE)
if(NOT _first EQUAL 0 OR NOT _last EQUAL 0)
  message(FATAL_ERROR "The byte order mark must stay at the start of the module wrapper:\n${_wrapper}")
endif()
