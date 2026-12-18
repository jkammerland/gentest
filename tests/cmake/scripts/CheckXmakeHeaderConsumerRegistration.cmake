if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckXmakeHeaderConsumerRegistration.cmake: SOURCE_DIR not set")
endif()

find_program(_xmake NAMES xmake)
if(NOT _xmake)
  message(STATUS "GENTEST_SKIP_TEST: xmake not found; skipping Xmake consumer target registration check.")
  return()
endif()

set(_gentest_xmake_root "${CMAKE_CURRENT_BINARY_DIR}")
if(DEFINED BUILD_ROOT AND NOT "${BUILD_ROOT}" STREQUAL "")
  set(_gentest_xmake_root "${BUILD_ROOT}")
endif()

set(_gentest_clang_search_paths "")
foreach(_compiler_path IN ITEMS "${CXX_COMPILER}" "${C_COMPILER}")
  if(_compiler_path)
    get_filename_component(_compiler_realpath "${_compiler_path}" REALPATH)
    if(_compiler_realpath)
      get_filename_component(_compiler_dir "${_compiler_realpath}" DIRECTORY)
    else()
      get_filename_component(_compiler_dir "${_compiler_path}" DIRECTORY)
    endif()
    list(APPEND _gentest_clang_search_paths "${_compiler_dir}")
  endif()
endforeach()
foreach(_cmake_dir IN ITEMS "${Clang_DIR}" "${LLVM_DIR}")
  if(_cmake_dir)
    get_filename_component(_llvm_prefix "${_cmake_dir}" DIRECTORY)
    get_filename_component(_llvm_prefix "${_llvm_prefix}" DIRECTORY)
    get_filename_component(_llvm_prefix "${_llvm_prefix}" DIRECTORY)
    list(APPEND _gentest_clang_search_paths "${_llvm_prefix}/bin")
  endif()
endforeach()
if(APPLE)
  list(APPEND _gentest_clang_search_paths
    /opt/homebrew/opt/llvm@23/bin
    /opt/homebrew/opt/llvm@22/bin
    /opt/homebrew/opt/llvm@21/bin
    /opt/homebrew/opt/llvm@20/bin
    /usr/local/opt/llvm/bin)
endif()
list(APPEND _gentest_clang_search_paths
  /usr/bin
  /bin
  /usr/lib64/llvm23/bin
  /usr/lib64/llvm22/bin
  /usr/lib64/llvm21/bin
  /usr/lib64/llvm20/bin
  /usr/lib/llvm-23/bin
  /usr/lib/llvm-22/bin
  /usr/lib/llvm-21/bin
  /usr/lib/llvm-20/bin)
list(REMOVE_DUPLICATES _gentest_clang_search_paths)

find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_cxx)
  find_program(_clang_cxx NAMES clang++-23 clang++-22 clang++-21 clang++-20 clang++-19 clang++)
endif()
if(NOT _clang_cxx)
  message(STATUS "GENTEST_SKIP_TEST: clang++ not found; skipping Xmake consumer target registration check.")
  return()
endif()

find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang
  PATHS ${_gentest_clang_search_paths}
  NAMES_PER_DIR NO_DEFAULT_PATH)
if(NOT _clang_cc)
  find_program(_clang_cc NAMES clang-23 clang-22 clang-21 clang-20 clang-19 clang)
endif()
if(NOT _clang_cc)
  message(STATUS "GENTEST_SKIP_TEST: clang not found; skipping Xmake consumer target registration check.")
  return()
endif()

set(_xmake_file "${SOURCE_DIR}/xmake.lua")
if(NOT EXISTS "${_xmake_file}")
  message(FATAL_ERROR "Missing xmake.lua: ${_xmake_file}")
endif()

set(_tmp_dir "${_gentest_xmake_root}/tmp_xmake_target_registration")
set(_xmake_global_dir "${_gentest_xmake_root}/xg")
if(WIN32)
  set(_tmp_dir "${_gentest_xmake_root}/xr")
endif()
file(REMOVE_RECURSE "${_tmp_dir}")
file(REMOVE_RECURSE "${_xmake_global_dir}")
file(MAKE_DIRECTORY "${_tmp_dir}")
file(MAKE_DIRECTORY "${_tmp_dir}/tmp")
file(COPY_FILE "${_xmake_file}" "${_tmp_dir}/xmake.lua")
if(EXISTS "${SOURCE_DIR}/xmake")
  file(COPY "${SOURCE_DIR}/xmake" DESTINATION "${_tmp_dir}")
endif()
file(MAKE_DIRECTORY "${_tmp_dir}/tests")
file(MAKE_DIRECTORY "${_tmp_dir}/include")
file(MAKE_DIRECTORY "${_tmp_dir}/src")
file(COPY "${SOURCE_DIR}/tests/consumer" DESTINATION "${_tmp_dir}/tests")
file(COPY "${SOURCE_DIR}/include/gentest" DESTINATION "${_tmp_dir}/include")
file(COPY_FILE "${SOURCE_DIR}/src/gentest_main.cpp" "${_tmp_dir}/src/gentest_main.cpp")

set(_xmake_env
  "GENTEST_CODEGEN_HOST_CLANG=${_clang_cxx}"
  "CC=${_clang_cc}"
  "CXX=${_clang_cxx}"
  "TMPDIR=${_tmp_dir}/tmp"
  "XMAKE_GLOBALDIR=${_xmake_global_dir}")

set(_xmake_show_args
  -P "${_tmp_dir}" -F "${_tmp_dir}/xmake.lua")
set(_xmake_config_args
  f -P "${_tmp_dir}" -F "${_tmp_dir}/xmake.lua" -m debug -c -y
  "--cc=${_clang_cc}"
  "--cxx=${_clang_cxx}")
if(WIN32)
  list(APPEND _xmake_config_args "--toolchain=llvm")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" ${_xmake_config_args}
  RESULT_VARIABLE _cfg_rc
  OUTPUT_VARIABLE _cfg_out
  ERROR_VARIABLE _cfg_err)
if(NOT _cfg_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake configure failed for clean header consumer registration check.\n"
    "stdout:\n${_cfg_out}\n"
    "stderr:\n${_cfg_err}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" show ${_xmake_show_args} -l targets
  RESULT_VARIABLE _list_rc
  OUTPUT_VARIABLE _list_out
  ERROR_VARIABLE _list_err)
if(NOT _list_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake show -l targets failed for clean header consumer registration check.\n"
    "stdout:\n${_list_out}\n"
    "stderr:\n${_list_err}")
endif()

foreach(_target
    gentest_consumer_header_mocks_xmake
    gentest_consumer_header_xmake
    gentest_consumer_module_mocks_xmake
    gentest_consumer_module_xmake
    gentest_unit_xmake)
  string(FIND "${_list_out}" "${_target}" _target_pos)
  if(_target_pos EQUAL -1)
    message(FATAL_ERROR
      "Expected Xmake target '${_target}' to be registered from a clean xmake.lua parse.\n"
      "xmake output:\n${_list_out}")
  endif()
endforeach()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" show ${_xmake_show_args} -t gentest_consumer_header_xmake
  RESULT_VARIABLE _target_rc
  OUTPUT_VARIABLE _target_out
  ERROR_VARIABLE _target_err)
if(NOT _target_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake show -t gentest_consumer_header_xmake failed for clean header consumer registration check.\n"
    "stdout:\n${_target_out}\n"
    "stderr:\n${_target_err}")
endif()
string(REPLACE "\\" "/" _target_out_norm "${_target_out}")

string(FIND "${_target_out_norm}" "gentest_consumer_header_mocks_xmake" _dep_pos)
if(_dep_pos EQUAL -1)
  message(FATAL_ERROR
    "gentest_consumer_header_xmake should depend on gentest_consumer_header_mocks_xmake.\n"
      "xmake target output:\n${_target_out}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" show ${_xmake_show_args} -t gentest_consumer_header_mocks_xmake
  RESULT_VARIABLE _header_mocks_rc
  OUTPUT_VARIABLE _header_mocks_out
  ERROR_VARIABLE _header_mocks_err)
if(NOT _header_mocks_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake show -t gentest_consumer_header_mocks_xmake failed for clean header registration check.\n"
    "stdout:\n${_header_mocks_out}\n"
    "stderr:\n${_header_mocks_err}")
endif()
string(REPLACE "\\" "/" _header_mocks_out_norm "${_header_mocks_out}")

foreach(_expected IN ITEMS
    "gentest_consumer_mocks.hpp"
    "header_mock_defs.hpp"
    "service.hpp")
  string(FIND "${_header_mocks_out_norm}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "gentest_consumer_header_mocks_xmake should expose '${_expected}'.\n"
      "xmake target output:\n${_header_mocks_out}")
  endif()
endforeach()

foreach(_expected_source IN ITEMS
    "tests/consumer/cases.cpp"
    "tu_0000_cases.header_registration.gentest.cpp")
  string(FIND "${_target_out_norm}" "${_expected_source}" _source_pos)
  if(_source_pos EQUAL -1)
    message(FATAL_ERROR
      "gentest_consumer_header_xmake should compile '${_expected_source}'.\n"
      "xmake target output:\n${_target_out}")
  endif()
endforeach()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" show ${_xmake_show_args} -t gentest_consumer_header_only_xmake
  RESULT_VARIABLE _header_only_rc
  OUTPUT_VARIABLE _header_only_out
  ERROR_VARIABLE _header_only_err)
if(NOT _header_only_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake show -t gentest_consumer_header_only_xmake failed for clean header registration check.\n"
    "stdout:\n${_header_only_out}\n"
    "stderr:\n${_header_only_err}")
endif()
string(REPLACE "\\" "/" _header_only_out_norm "${_header_only_out}")

string(FIND "${_header_only_out_norm}" "tu_0000_header_only_cases.header_registration.gentest.cpp" _header_only_source_pos)
if(_header_only_source_pos EQUAL -1)
  message(FATAL_ERROR
    "gentest_consumer_header_only_xmake should compile its generated registration source.\n"
    "xmake target output:\n${_header_only_out}")
endif()
string(FIND "${_header_only_out_norm}" "cases.cpp" _header_only_authored_pos)
if(NOT _header_only_authored_pos EQUAL -1)
  message(FATAL_ERROR
    "gentest_consumer_header_only_xmake must not compile an authored cases.cpp.\n"
    "xmake target output:\n${_header_only_out}")
endif()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" show ${_xmake_show_args} -t gentest_consumer_module_mocks_xmake
  RESULT_VARIABLE _module_mocks_rc
  OUTPUT_VARIABLE _module_mocks_out
  ERROR_VARIABLE _module_mocks_err)
if(NOT _module_mocks_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake show -t gentest_consumer_module_mocks_xmake failed for clean module registration check.\n"
    "stdout:\n${_module_mocks_out}\n"
    "stderr:\n${_module_mocks_err}")
endif()
string(REPLACE "\\" "/" _module_mocks_out_norm "${_module_mocks_out}")

foreach(_expected IN ITEMS
    "gentest/consumer_mocks.cppm"
    "gentest"
    "service_module.cppm"
    "module_mock_defs.cppm")
  string(FIND "${_module_mocks_out_norm}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "gentest_consumer_module_mocks_xmake should expose '${_expected}'.\n"
      "xmake target output:\n${_module_mocks_out}")
  endif()
endforeach()

execute_process(
  COMMAND "${CMAKE_COMMAND}" -E env ${_xmake_env}
          "${_xmake}" show ${_xmake_show_args} -t gentest_consumer_module_xmake
  RESULT_VARIABLE _module_target_rc
  OUTPUT_VARIABLE _module_target_out
  ERROR_VARIABLE _module_target_err)
if(NOT _module_target_rc EQUAL 0)
  message(FATAL_ERROR
    "xmake show -t gentest_consumer_module_xmake failed for clean module registration check.\n"
    "stdout:\n${_module_target_out}\n"
    "stderr:\n${_module_target_err}")
endif()
string(REPLACE "\\" "/" _module_target_out_norm "${_module_target_out}")

foreach(_expected IN ITEMS
    "gentest_consumer_module_mocks_xmake"
    "gentest"
    "GENTEST_CONSUMER_USE_MODULES=1"
    "tests/consumer/main.cpp"
    "tests/consumer/cases.cppm"
    "tu_0000_cases.registration.gentest.cpp")
  string(FIND "${_module_target_out_norm}" "${_expected}" _expected_pos)
  if(_expected_pos EQUAL -1)
    message(FATAL_ERROR
      "gentest_consumer_module_xmake should expose '${_expected}'.\n"
      "xmake target output:\n${_module_target_out}")
  endif()
endforeach()
