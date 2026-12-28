# Compiles tests/regressions/async_discarded_awaitable_probe.cpp with discarded
# results as errors. Awaiting a helper must compile; dropping its co_await must not.
foreach(_required IN ITEMS BUILD_ROOT SOURCE_DIR CXX_COMPILER)
  if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
    message(FATAL_ERROR "CheckAsyncDiscardedAwaitable.cmake: ${_required} not set")
  endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

file(REMOVE_RECURSE "${BUILD_ROOT}")
file(MAKE_DIRECTORY "${BUILD_ROOT}")
file(TO_CMAKE_PATH "${SOURCE_DIR}" _source_dir_norm)

# GCC reports a discarded result as unused-result, Clang as unused-value.
set(_extra_args "-Werror=unused-result" "-Werror=unused-value")
gentest_append_host_apple_sysroot_compile_args(_extra_args)
if(DEFINED CXX_COMPILER_TARGET AND NOT "${CXX_COMPILER_TARGET}" STREQUAL "" AND CXX_COMPILER_ID MATCHES "^(Clang|AppleClang)$")
  list(APPEND _extra_args "--target=${CXX_COMPILER_TARGET}")
endif()
if(DEFINED CXX_SYSROOT AND NOT "${CXX_SYSROOT}" STREQUAL "")
  list(APPEND _extra_args "--sysroot=${CXX_SYSROOT}")
endif()
if(DEFINED CXX_FLAGS AND NOT "${CXX_FLAGS}" STREQUAL "")
  separate_arguments(_configured_cxx_flags NATIVE_COMMAND "${CXX_FLAGS}")
  list(APPEND _extra_args ${_configured_cxx_flags})
endif()

function(_gentest_compile_probe out_rc out_text name)
  gentest_make_compile_only_command_args(
    _compile_args
    COMPILER "${CXX_COMPILER}"
    COMPILER_ARG1 "${CXX_COMPILER_ARG1}"
    STD "-std=c++20"
    SOURCE "${_source_dir_norm}/tests/regressions/async_discarded_awaitable_probe.cpp"
    OBJECT "${BUILD_ROOT}/${name}.o"
    INCLUDE_ARGS "-I${_source_dir_norm}/include"
    EXTRA_ARGS ${_extra_args} ${ARGN})
  execute_process(
    COMMAND ${_compile_args}
    WORKING_DIRECTORY "${BUILD_ROOT}"
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _err)
  set(${out_rc} "${_rc}" PARENT_SCOPE)
  set(${out_text} "${_out}\n${_err}" PARENT_SCOPE)
endfunction()

_gentest_compile_probe(_rc _text awaited)
if(NOT _rc EQUAL 0)
  message(FATAL_ERROR "An awaited helper must compile:\n${_text}")
endif()

_gentest_compile_probe(_rc _text discarded -DDISCARD)
if(_rc EQUAL 0)
  message(FATAL_ERROR "A helper called without co_await compiled without a diagnostic; its checks would never run")
endif()
string(FIND "${_text}" "nodiscard" _position)
if(_position EQUAL -1)
  message(FATAL_ERROR "The discarded helper failed for another reason:\n${_text}")
endif()

# GCC doesn't diagnose the discarded result of a co_await expression.
if(CXX_COMPILER_ID MATCHES "^(Clang|AppleClang)$")
  _gentest_compile_probe(_rc _text discarded_result -DDISCARD_RESULT)
  string(FIND "${_text}" "nodiscard" _position)
  if(_rc EQUAL 0 OR _position EQUAL -1)
    message(FATAL_ERROR "The discarded result of wait_for() must be diagnosed:\n${_text}")
  endif()
endif()
