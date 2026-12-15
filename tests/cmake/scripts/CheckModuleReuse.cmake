include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

gentest_resolve_clang_fixture_compilers(_clang _clangxx)
gentest_find_clang_scan_deps(_scan_deps "${_clangxx}")
if(NOT _clangxx OR NOT _scan_deps)
  gentest_skip_test("Module reuse requires Clang and clang-scan-deps")
  return()
endif()

set(_dir "${BUILD_ROOT}/module_reuse")
set(_out "${_dir}/generated")
set(_provider "${_dir}/linked/gentest.cppm")
set(_consumer "${_dir}/consumer.cppm")
set(_header "${_dir}/linked/value.h")
set(_cache "${_out}/.gentest-module")
file(REMOVE_RECURSE "${_dir}")
file(MAKE_DIRECTORY "${_out}" "${_dir}/linked")

# The importing case checks the actual value exported by the loaded PCM.
file(WRITE "${_provider}" [=[
module;
#include "value.h"
#if __has_include("optional.h")
#include "optional.h"
#endif
export module gentest;
export inline constexpr int answer = VALUE + OFFSET;
]=])
file(WRITE "${_header}" "#define VALUE 40\n")

function(check_reuse expected offset value)
  file(WRITE "${_consumer}" "export module cases;
import gentest;
${_layout_check}
export namespace example {
[[using gentest: test(\"check_${value}\")]] void check${value}() { static_assert(answer == ${value}); }
}
")

  # Clang requires matching structure packing when importing a PCM.
  gentest_fixture_make_compdb_entry(_consumer_cmd DIRECTORY "${_dir}" FILE "${_consumer}"
    ARGUMENTS "${_clangxx}" -std=c++20 ${_consumer_flags} -c "${_consumer}")
  gentest_fixture_write_compdb("${_dir}/compile_commands.json" "${_consumer_cmd}")
  gentest_fixture_make_compdb_entry(_provider_cmd DIRECTORY "${_dir}" FILE "${_provider}"
    ARGUMENTS "${_clangxx}" -std=c++20 ${_config_args} "-DOFFSET=${offset}" -c "${_provider}")
  gentest_fixture_write_compdb("${_dir}/linked/compile_commands.json" "${_provider_cmd}")

  gentest_check_run_or_fail(
    COMMAND "${CMAKE_COMMAND}" -E env GENTEST_CODEGEN_LOG_PRECOMPILE=1 "${PROG}" --reuse-modules
      --compdb "${_dir}" "--module-provider-compdb=${_dir}/linked" --clang-scan-deps "${_scan_deps}"
      --host-clang "${_clangxx}" --tu-out-dir "${_out}" --tu-header-output "${_out}/cases.gentest.h"
      --module-registration-output "${_out}/tu_0000_consumer.registration.gentest.cpp"
      --artifact-manifest "${_out}/manifest.json" --depfile "${_out}/deps.d"
      --source-root "${_dir}" "${_consumer}" -- -DGENTEST_CODEGEN=1 -Wno-unknown-attributes
    WORKING_DIRECTORY "${_dir}" OUTPUT_VARIABLE _log)
  file(READ "${_out}/cases.gentest.h" _registration)
  file(READ "${_out}/deps.d" _deps)
  if(NOT _registration MATCHES "::example::check${value}" OR NOT _deps MATCHES "value[.]h")
    message(FATAL_ERROR "Missing case or header dependency for ${value}")
  endif()
  if(expected STREQUAL "warning" AND NOT _log MATCHES "deprecated")
    message(FATAL_ERROR "The module warning was lost.\n${_log}")
  endif()
  if(expected STREQUAL "hit")
    if(NOT _log MATCHES "reused precompiled module 'gentest'" OR _log MATCHES "precompile command for 'gentest'")
      message(FATAL_ERROR "Expected reuse for ${value}.\n${_log}")
    endif()
  elseif(NOT _log MATCHES "precompile command for 'gentest'")
    message(FATAL_ERROR "Expected a precompile for ${value}.\n${_log}")
  endif()
endfunction()

check_reuse(miss 1 41)
check_reuse(hit 1 41)
check_reuse(miss 2 42)
file(WRITE "${_header}" "#define VALUE 41\n")
check_reuse(miss 2 43)
file(WRITE "${_dir}/linked/optional.h" "#undef VALUE\n#define VALUE 42\n")
check_reuse(miss 2 44)
check_reuse(hit 2 44)

# Reject a damaged snapshot and replace it with a usable one.
file(APPEND "${_cache}" "corrupt")
check_reuse(miss 2 44)
check_reuse(hit 2 44)

# A default driver config can change layout without changing the source
# or preprocessed tokens. Reuse must follow the effective frontend flags.
set(_config_args "--config-user-dir=${_dir}/config" "--config-system-dir=${_dir}/config")
file(MAKE_DIRECTORY "${_dir}/config")
file(APPEND "${_provider}" [=[
struct Layout { char first; int second; };
export inline constexpr int layout_size = sizeof(Layout);
]=])
execute_process(COMMAND "${_clangxx}" -dumpmachine OUTPUT_VARIABLE _triple
  OUTPUT_STRIP_TRAILING_WHITESPACE COMMAND_ERROR_IS_FATAL ANY)
set(_config "${_dir}/config/${_triple}-clang++.cfg")

set(_consumer_flags "-fpack-struct=8")
file(WRITE "${_config}" "${_consumer_flags}\n")
set(_layout_check "static_assert(layout_size == 8);")
check_reuse(miss 2 44)
check_reuse(hit 2 44)

set(_consumer_flags "-fpack-struct=1")
file(WRITE "${_config}" "${_consumer_flags}\n")
set(_layout_check "static_assert(layout_size == 5);")
check_reuse(miss 2 44)
check_reuse(hit 2 44)

# A relative config directory can resolve differently during the probe.
set(_config_args "--config-user-dir=config" "--config-system-dir=config")
check_reuse(miss 2 44)
check_reuse(miss 2 44)

unset(_consumer_flags)
unset(_layout_check)
unset(_config_args)

# Semantic warnings are invisible to the preprocessor. Emit them every time.
file(APPEND "${_provider}" [=[
[[deprecated]] inline constexpr int old_value = 1;
inline constexpr int warning_value = old_value;
]=])
check_reuse(warning 2 44)
check_reuse(warning 2 44)
