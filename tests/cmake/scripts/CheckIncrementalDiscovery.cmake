foreach(_required IN ITEMS SOURCE_DIR BUILD_ROOT GENTEST_SOURCE_DIR PROG CXX_COMPILER)
  if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
    message(FATAL_ERROR "CheckIncrementalDiscovery.cmake: ${_required} not set")
  endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")

gentest_find_supported_ninja(_ninja _ninja_reason)
if(NOT _ninja)
  message(FATAL_ERROR "Incremental discovery regression requires Ninja: ${_ninja_reason}")
endif()

set(_work_dir "${BUILD_ROOT}/incremental_discovery")
gentest_remove_fixture_path("${_work_dir}")
file(MAKE_DIRECTORY "${_work_dir}")

set(_cache_args
  "-DGENTEST_SOURCE_DIR=${GENTEST_SOURCE_DIR}"
  "-DGENTEST_CODEGEN_EXECUTABLE=${PROG}"
  "-DCMAKE_MAKE_PROGRAM=${_ninja}"
  "-DCMAKE_CXX_COMPILER=${CXX_COMPILER}"
  "-DCMAKE_BUILD_TYPE=RelWithDebInfo")
if(DEFINED TOOLCHAIN_FILE AND NOT "${TOOLCHAIN_FILE}" STREQUAL "")
  list(APPEND _cache_args "-DCMAKE_TOOLCHAIN_FILE=${TOOLCHAIN_FILE}")
endif()
if(DEFINED GENTEST_CODEGEN_HOST_CLANG AND NOT "${GENTEST_CODEGEN_HOST_CLANG}" STREQUAL "")
  list(APPEND _cache_args "-DGENTEST_CODEGEN_HOST_CLANG=${GENTEST_CODEGEN_HOST_CLANG}")
endif()

set(_src "${_work_dir}/src")
set(_build "${_work_dir}/build")
set(_generated "${_build}/generated")
file(MAKE_DIRECTORY "${_src}")
file(WRITE "${_src}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.31)
project(discovery LANGUAGES CXX)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)
set(CMAKE_CXX_SCAN_FOR_MODULES OFF)
include("${GENTEST_SOURCE_DIR}/cmake/GentestCodegen.cmake")
add_library(cases STATIC main.cpp)
if(NOT SINGLE_INPUT)
  if(LIST_DETAIL)
    target_sources(cases PRIVATE detail.hpp other.hpp)
  else()
    target_sources(cases PRIVATE primary.hpp other.hpp)
  endif()
endif()
target_compile_features(cases PRIVATE cxx_std_20)
target_compile_definitions(cases PRIVATE ENABLE_EXTRA=${EXTRA})
gentest_attach_codegen(cases OUTPUT_DIR "${CMAKE_BINARY_DIR}/generated")
get_target_property(_target cases GENTEST_CODEGEN_DEP_TARGET)
file(WRITE "${CMAKE_BINARY_DIR}/target.txt" "${_target}")
]=])
file(WRITE "${_src}/main.cpp" "#include \"primary.hpp\"\n")
file(WRITE "${_src}/primary.hpp" [=[
#pragma once
#include "detail.hpp"
#if __has_include("optional.hpp")
[[gentest::test("case_optional")]] void optional_case();
#endif
]=])
file(WRITE "${_src}/detail.hpp" "[[gentest::test(\"case_before\")]] void changing();\n")
file(WRITE "${_src}/other.hpp" [=[
#pragma once
namespace gentest {
template <typename T> class awaitable;
}

namespace suite {
struct [[gentest::fixture(global)]] Global {};
struct [[gentest::fixture(suite)]] Data {};
[[using gentest: test("stable"), tag("sample")]] void stable(Data&);

template <typename T>
[[using gentest: test("typed"), template(T, int, long), parameters(value, 3, 5)]]
void typed(int value, Global&);

[[gentest::test("background")]] gentest::awaitable<void> background(Data&);
[[using gentest: bench("timed"), baseline, bench_once, bench_warmup(0), bench_time("supplied"), items_per_call(7)]]
void timed(Data&, Global&);
[[using gentest: jitter("latency"), owner("perf")]] void latency();
[[using gentest: test("fatal"), death]] void fatal(int code);
[[using gentest: test("disabled"), skip("pending")]] void disabled();
}
#if ENABLE_EXTRA
[[gentest::test("case_extra")]] void extra_case();
#endif
]=])

set(ENV{GENTEST_CODEGEN_LOG_CACHE} 1)
set(_configure "${CMAKE_COMMAND}" -G Ninja -S "${_src}" -B "${_build}" ${_cache_args}
    -DGENTEST_CODEGEN_JOBS=2)
gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=0)
file(READ "${_build}/target.txt" _target)
set(_command "${CMAKE_COMMAND}" --build "${_build}" --target "${_target}")

function(_force_discovery)
  # Force discovery even for edits invisible to Ninja, such as a new __has_include match.
  file(GLOB _manifest "${_generated}/*.artifact_manifest.json")
  if(_manifest)
    file(REMOVE ${_manifest})
  endif()
endfunction()

function(_generate hits misses)
  # Changing the input list already triggers Ninja. Keep the manifest in that
  # case so codegen can remove the previous header's registration.
  if(NOT _changed_inputs)
    _force_discovery()
  endif()
  gentest_check_run_or_fail(COMMAND ${_command} OUTPUT_VARIABLE _out)
  foreach(_kind IN ITEMS hit miss)
    string(REGEX MATCHALL "discovery ${_kind} for" _matches "${_out}")
    list(LENGTH _matches _count)
    if((_kind STREQUAL "hit" AND NOT _count EQUAL hits) OR (_kind STREQUAL "miss" AND NOT _count EQUAL misses))
      message(FATAL_ERROR "Expected ${hits} hits and ${misses} misses.\n${_out}")
    endif()
  endforeach()

  file(GLOB _files "${_generated}/*.cpp" "${_generated}/*.gentest.d" "${_generated}/*.artifact_manifest.json")
  list(LENGTH _files _count)
  if(NOT _count EQUAL 5)
    message(FATAL_ERROR "Expected three registration sources, depfile and manifest, got ${_files}")
  endif()
  set(_text "")
  foreach(_file IN LISTS _files)
    file(READ "${_file}" _part)
    string(APPEND _text "${_part}")
  endforeach()
  foreach(_expected IN LISTS ARGN)
    if(NOT _text MATCHES "${_expected}")
      message(FATAL_ERROR "Missing '${_expected}' in ${_text}")
    endif()
  endforeach()
  set(_artifacts "${_text}" PARENT_SCOPE)
endfunction()

# Only the authored file and the unreached header need discovery.
_generate(0 2 case_before stable sample)
# Assert non-default fields before comparing all cached and uncached artifacts.
_generate(2 0 case_before stable
  "suite/typed<int>[(]3[)]" "suite/typed<long>[(]5[)]" "suite::Global"
  "is_async = true" "is_death = true" "is_jitter = true" "pending"
  "BenchmarkExecution::Once" "BenchmarkTimeSource::Supplied" "items_per_call = 7ULL")
file(WRITE "${_src}/detail.hpp" "[[gentest::test(\"case_after\")]] void changing();\n")
_generate(1 1 case_after stable)
if(_artifacts MATCHES "case_before")
  message(FATAL_ERROR "Stale case after dependency edit")
endif()
file(WRITE "${_src}/optional.hpp" "")
_generate(1 1 case_optional stable)
gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=1)
_generate(0 2 case_extra stable)

# An attribute can come from a macro in another file.
file(WRITE "${_src}/attributes.hpp" "#define CASE [[gentest::test(\"macro_before\")]]\n")
file(WRITE "${_src}/detail.hpp" "#include \"attributes.hpp\"\nCASE void changing();\n")
_generate(1 1 macro_before stable)
file(WRITE "${_src}/attributes.hpp" "#define CASE [[gentest::test(\"macro_after\")]]\n")
_generate(1 1 macro_after stable)
if(_artifacts MATCHES "macro_before")
  message(FATAL_ERROR "Stale case after an attribute macro changed")
endif()
file(WRITE "${_src}/detail.hpp" "[[gentest::test(\"case_after\")]] void changing();\n")
_generate(1 1 case_after stable)

# A normal include can become a system header only after Clang enters the file.
# Change its membership without touching any bytes and keep the authored slot fixed.
file(WRITE "${_src}/detail.hpp" "#pragma GCC system_header\n[[gentest::test(\"listed_detail\")]] void changing();\n")
_generate(1 1 case_optional stable)
if(_artifacts MATCHES "listed_detail")
  message(FATAL_ERROR "Unlisted system header contributed a case")
endif()
set(_without_detail "${_artifacts}")
set(_changed_inputs TRUE)
gentest_check_run_or_fail(COMMAND ${_configure} -DLIST_DETAIL=ON)
_generate(1 1 listed_detail stable)
gentest_check_run_or_fail(COMMAND ${_configure} -DLIST_DETAIL=OFF)
_generate(1 1 case_optional stable)
unset(_changed_inputs)
if(NOT _artifacts STREQUAL _without_detail)
  message(FATAL_ERROR "Unlisting a system header did not restore the original registrations")
endif()
file(WRITE "${_src}/detail.hpp" "[[gentest::test(\"case_after\")]] void changing();\n")

# Drop the include, activating the previously covered header.
file(WRITE "${_src}/main.cpp" "// separate declarations\n")
_generate(1 2 case_after stable case_extra)
file(WRITE "${_generated}/.gentest-discovery/0.bin" "truncated")
_generate(2 1 case_after stable case_extra)

# Conflicts must still be diagnosed across fresh and reused results.
file(APPEND "${_src}/detail.hpp" "namespace suite { [[gentest::test(\"stable\")]] void conflict(); }\n")
_force_discovery()
execute_process(COMMAND ${_command} RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
if(_rc EQUAL 0 OR NOT "${_out}${_err}" MATCHES "duplicate test name .*stable" OR
   NOT _out MATCHES "discovery hit for '[^']*other[.]hpp'" OR
   NOT _out MATCHES "discovery miss for '[^']*primary[.]hpp'")
  message(FATAL_ERROR "Expected conflict with cached case.\n${_out}${_err}")
endif()
file(WRITE "${_src}/detail.hpp" "[[gentest::test(\"fixed\")]] void changing();\n")
_generate(2 1 fixed stable case_extra)
_generate(3 0 fixed stable case_extra)

# Replace a header by an equal copy and give its old file to another header.
# A cached result must not take the declaration in that file for its own.
file(RENAME "${_src}/detail.hpp" "${_src}/moved.hpp")
file(COPY_FILE "${_src}/moved.hpp" "${_src}/detail.hpp")
file(WRITE "${_src}/moved.hpp" "[[gentest::test(\"moved\")]] void moved();\n")
file(APPEND "${_src}/other.hpp" "#include \"moved.hpp\"\n")
if(CMAKE_HOST_WIN32)
  # LLVM identifies a file by its path here, so detail.hpp is unchanged.
  _generate(2 1 fixed moved stable case_extra)
else()
  _generate(1 2 fixed moved stable case_extra)
endif()
_generate(3 0 fixed moved stable case_extra)

# Time-dependent macros must always be parsed, even with identical file bytes.
file(WRITE "${_src}/main.cpp" "const char* built = __TIME__;\n")
_generate(2 1 fixed stable case_extra)
_generate(2 1 fixed stable case_extra)
file(WRITE "${_src}/main.cpp" "// separate declarations\n")
_generate(3 0 fixed stable case_extra)
set(_cached "${_artifacts}")

# Compare the entire generated result with normal discovery.
gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=1 -DGENTEST_CODEGEN_INCREMENTAL=OFF)
_generate(0 0 fixed stable case_extra)
if(NOT _artifacts STREQUAL _cached)
  message(FATAL_ERROR "Cached output differs from full discovery")
endif()

function(_check_clean)
  set(_cache "${_generated}/.gentest-discovery")
  if(NOT EXISTS "${_cache}/0.bin")
    message(FATAL_ERROR "Expected a populated discovery cache before clean")
  endif()

  file(WRITE "${_generated}/keep.txt" "unrelated")
  gentest_check_run_or_fail(COMMAND "${CMAKE_COMMAND}" --build "${_build}" --target clean)
  if(EXISTS "${_cache}" OR NOT EXISTS "${_generated}/keep.txt")
    message(FATAL_ERROR "Clean must remove the discovery cache and preserve unrelated files")
  endif()
endfunction()

# The OFF configuration must still clean snapshots written while enabled.
_check_clean()
gentest_check_run_or_fail(COMMAND ${_command})
if(EXISTS "${_generated}/.gentest-discovery")
  message(FATAL_ERROR "Discovery cache recreated while incremental discovery was disabled")
endif()

# Re-enabling starts cold. Reducing the input count must not lose the clean rule.
list(APPEND _configure -DGENTEST_CODEGEN_INCREMENTAL=ON)
gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=1)
_generate(0 3 fixed stable case_extra)
gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=1 -DSINGLE_INPUT=ON)
_check_clean()

# Model a separately installed tool that accepts the registration protocol
# but has no incremental option. Verify discovery still produces real cases.
if(CMAKE_HOST_UNIX)
  set(_legacy "${_work_dir}/legacy-codegen")
  file(WRITE "${_legacy}" [=[#!/bin/sh
if [ "$1" = "--help" ]; then
  echo "  --textual-registration-output"
  exit 0
fi
for arg in "$@"; do
  if [ "$arg" = "--incremental" ] || [ "$arg" = "--header-registration-output" ]; then
    echo "unknown option: $arg" >&2
    exit 1
  fi
done
exec "$TEST_CODEGEN" "$@"
]=])
  file(CHMOD "${_legacy}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(ENV{TEST_CODEGEN} "${PROG}")
  gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=1 -DSINGLE_INPUT=OFF "-DGENTEST_CODEGEN_EXECUTABLE=${_legacy}")
  _generate(0 0 fixed stable case_extra)

  # A current host tool advertises both options in a single help probe.
  set(_current "${_work_dir}/current-codegen")
  file(WRITE "${_current}" [=[#!/bin/sh
if [ "$1" = "--help" ]; then
  echo probe >> "$TEST_PROBES"
fi
for arg in "$@"; do
  if [ "$arg" = "--textual-registration-output" ]; then
    echo "expected --header-registration-output" >&2
    exit 1
  fi
done
exec "$TEST_CODEGEN" "$@"
]=])
  file(CHMOD "${_current}" PERMISSIONS OWNER_READ OWNER_WRITE OWNER_EXECUTE)
  set(ENV{TEST_PROBES} "${_work_dir}/probes")
  gentest_check_run_or_fail(COMMAND ${_configure} -DEXTRA=1 -DSINGLE_INPUT=OFF "-DGENTEST_CODEGEN_EXECUTABLE=${_current}")
  file(STRINGS "$ENV{TEST_PROBES}" _probes)
  if(NOT "${_probes}" STREQUAL "probe")
    message(FATAL_ERROR "Expected one host tool probe, got '${_probes}'")
  endif()
  _generate(0 3 fixed stable case_extra)
endif()

# A different spelling of the same output must never retire a live registration.
set(_dir "${_work_dir}/ownership")
file(MAKE_DIRECTORY "${_dir}")
file(WRITE "${_dir}/a.hpp" "[[gentest::test]] inline void example() {}\n")
set(_manifest "${_dir}/suite.artifact_manifest.json")
set(_slot "tu_0000_a.header_registration.gentest.cpp")
set(_start "${PROG}" --prune-registrations --artifact-manifest "${_manifest}" --tu-out-dir "${_dir}")
set(_end --input-kind header "${_dir}/a.hpp" -- -std=c++20)
foreach(_parent IN ITEMS "${_dir}" "${_dir}/.")
  gentest_check_run_or_fail(COMMAND ${_start} --header-registration-output "${_parent}/${_slot}" ${_end})
  if(NOT EXISTS "${_dir}/${_slot}")
    message(FATAL_ERROR "Lost live registration under ${_parent}")
  endif()
endforeach()

# Fail after rendering the new slot. The next successful build must still know
# which output the old manifest owned.
set(_replace ${_start} --header-registration-output "${_dir}/tu_0000_b.header_registration.gentest.cpp")
file(SHA256 "${_manifest}" _before)
execute_process(COMMAND ${_replace} --depfile "${_dir}/a.hpp/invalid" ${_end}
  RESULT_VARIABLE _rc ERROR_VARIABLE _err)
file(SHA256 "${_manifest}" _after)
if(_rc EQUAL 0 OR NOT _err MATCHES "failed to write depfile" OR NOT _before STREQUAL _after OR NOT EXISTS "${_dir}/${_slot}")
  message(FATAL_ERROR "Expected a depfile failure with the previous inventory intact. ${_err}")
endif()
gentest_check_run_or_fail(COMMAND ${_replace} ${_end})
if(EXISTS "${_dir}/${_slot}" OR NOT EXISTS "${_dir}/tu_0000_b.header_registration.gentest.cpp")
  message(FATAL_ERROR "Expected the successful build to retire the previous slot")
endif()

# Compare one header with the same slot in a serial scan and a parallel scan.
# Three headers leave two workers after Clang's serial warm-up.
set(_scan "${_work_dir}/scan")
file(MAKE_DIRECTORY "${_scan}")
file(WRITE "${_scan}/primary.hpp" [=[
namespace suite {
struct [[gentest::fixture(suite)]] Fixture {};
[[gentest::test("example")]] inline void example(Fixture&) {}
}
]=])
set(_first "${_scan}/tu_0000_primary.header_registration.gentest.cpp")
set(_base "${PROG}" --quiet-clang --tu-out-dir "${_scan}" --artifact-manifest "${_scan}/manifest.json"
    --input-kind header --header-registration-output "${_first}")
set(_worker "${_scan}/tu_0001_primary.header_registration.gentest.cpp")
set(_multi "${PROG}" --quiet-clang --tu-out-dir "${_scan}" --artifact-manifest "${_scan}/manifest.json" --incremental
    --input-kind header --header-registration-output "${_scan}/tu_0000_extra0.header_registration.gentest.cpp"
    --input-kind header --header-registration-output "${_worker}"
    --input-kind header --header-registration-output "${_scan}/tu_0002_extra2.header_registration.gentest.cpp")
set(_inputs "${_scan}/extra0.hpp" "${_scan}/primary.hpp" "${_scan}/extra2.hpp")
foreach(_index IN ITEMS 0 2)
  file(WRITE "${_scan}/extra${_index}.hpp" "[[gentest::test]] inline void extra${_index}() {}\n")
endforeach()

gentest_check_run_or_fail(COMMAND ${_base} "${_scan}/primary.hpp" -- -std=c++20)
file(READ "${_first}" _single)
if(NOT _single MATCHES "suite/example" OR NOT _single MATCHES "suite::Fixture")
  message(FATAL_ERROR "Missing case or fixture in single-input scan")
endif()
# The worker slot changes only the generated registrar name.
string(REPLACE "register_tu_0000" "register_tu_0001" _expected "${_single}")
foreach(_jobs IN ITEMS 3 1)
  file(WRITE "${_worker}" "// stale registration\n")
  gentest_check_run_or_fail(COMMAND ${_multi} --jobs=${_jobs} ${_inputs} -- -std=c++20 OUTPUT_VARIABLE _out)
  file(READ "${_worker}" _result)
  if(NOT _result STREQUAL _expected OR
     (_jobs EQUAL 3 AND NOT _out MATCHES "discovery miss for '[^']*primary[.]hpp'") OR
     (_jobs EQUAL 1 AND NOT _out MATCHES "discovery hit for '[^']*primary[.]hpp'"))
    message(FATAL_ERROR "Unexpected registration or cache state for jobs=${_jobs}.\n${_out}")
  endif()
endforeach()

# An invalid edit must trigger the same collector diagnostic in either path.
file(APPEND "${_scan}/primary.hpp" "[[using gentest: test, range(missing, 1, 1, 2)]] inline void invalid(int i) {}\n")
foreach(_mode IN ITEMS single multi)
  if(_mode STREQUAL "single")
    set(_args ${_base} "${_scan}/primary.hpp")
  else()
    set(_args ${_multi} --jobs=3 ${_inputs})
  endif()
  execute_process(COMMAND ${_args} -- -std=c++20 RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
  if(NOT _rc EQUAL 1 OR NOT "${_out}${_err}" MATCHES "primary[.]hpp:5: unknown parameter name 'missing' in parameters_range")
    message(FATAL_ERROR "Missing invalid-axis diagnostic in ${_mode} scan.\n${_out}${_err}")
  endif()
endforeach()
