include_guard(GLOBAL)
include("${CMAKE_CURRENT_LIST_DIR}/CodegenToolchain.cmake")

function(_gentest_resolve_supervisor out_executable)
    # Prefer an explicit host tool, then the source target or this installation.
    if(GENTEST_SUPERVISE_EXECUTABLE)
        cmake_path(ABSOLUTE_PATH GENTEST_SUPERVISE_EXECUTABLE NORMALIZE OUTPUT_VARIABLE _supervisor)
    elseif(NOT CMAKE_CROSSCOMPILING AND TARGET gentest_supervise)
        set(_supervisor "$<TARGET_FILE:gentest_supervise>")
    else()
        _gentest_find_installed_tool(_supervisor gentest_supervise)
        if(NOT _supervisor)
            get_filename_component(_host_tools "${GENTEST_CODEGEN_EXECUTABLE}" DIRECTORY)
            find_program(_host_supervisor NAMES gentest_supervise HINTS "${_host_tools}" PATHS ENV PATH
                NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE)
            set(_supervisor "${_host_supervisor}")
        endif()
    endif()
    set(${out_executable} "${_supervisor}" PARENT_SCOPE)
endfunction()

function(_gentest_append_args)
  # ARGV indices retain semicolons and unmatched brackets in individual names.
  set(index 0)
  while(index LESS ARGC)
    set(value "${ARGV${index}}")
    # Keep the original guard width for paths expanded from generator expressions later.
    set(equals "==")
    # A closing-delimiter prefix at the value's end can overlap our appended ']'.
    string(FIND "${value}" "]${equals}" close_pos)
    while(NOT close_pos EQUAL -1)
      string(APPEND equals "=")
      string(FIND "${value}" "]${equals}" close_pos)
    endwhile()
    string(APPEND script " [${equals}[\n${value}]${equals}]")
    math(EXPR index "${index} + 1")
  endwhile()
  set(script "${script}" PARENT_SCOPE)
endfunction()

function(_gentest_add_command name)
  string(APPEND script "${name}(")
  set(index 1)
  while(index LESS ARGC)
    _gentest_append_args("${ARGV${index}}")
    math(EXPR index "${index} + 1")
  endwhile()
  string(APPEND script ")\n")
  set(script "${script}" PARENT_SCOPE)
endfunction()

function(_gentest_write_discover_tests_script out_script)
    set(_gentest_script_dir "${CMAKE_BINARY_DIR}/gentest")
    file(MAKE_DIRECTORY "${_gentest_script_dir}")

    set(_gentest_add_tests_script "${_gentest_script_dir}/GentestAddTests.cmake")
    set(script)
    _gentest_add_command(include "${CMAKE_CURRENT_FUNCTION_LIST_FILE}")
    set(_gentest_helper_include "${script}")
    set(_gentest_script_content [====[
cmake_minimum_required(VERSION 3.31)

@_gentest_helper_include@

function(_gentest_wildcard_to_regex out_var pat)
  # Convert a simple wildcard (*, ?) pattern to an anchored CMake regex.
  set(_s "${pat}")
  string(REPLACE "\\" "\\\\" _s "${_s}")
  string(REPLACE "." "\\." _s "${_s}")
  string(REPLACE "+" "\\+" _s "${_s}")
  string(REPLACE "(" "\\(" _s "${_s}")
  string(REPLACE ")" "\\)" _s "${_s}")
  string(REPLACE "[" "\\[" _s "${_s}")
  string(REPLACE "]" "\\]" _s "${_s}")
  string(REPLACE "{" "\\{" _s "${_s}")
  string(REPLACE "}" "\\}" _s "${_s}")
  string(REPLACE "^" "\\^" _s "${_s}")
  string(REPLACE "$" "\\$" _s "${_s}")
  string(REPLACE "|" "\\|" _s "${_s}")
  string(REPLACE "*" ".*" _s "${_s}")
  string(REPLACE "?" "." _s "${_s}")
  set(${out_var} "^${_s}$" PARENT_SCOPE)
endfunction()

# CTest can continue evaluating the include after a string(JSON) error.
# Stop explicitly so a malformed inventory cannot be published.
macro(_gentest_inventory_field dest operation)
  string(JSON ${dest} ERROR_VARIABLE json_error ${operation} "${entry}" ${ARGN})
  if(NOT json_error STREQUAL "NOTFOUND")
    file(REMOVE "${pending_file}")
    message(FATAL_ERROR "Invalid gentest inventory: ${json_error}")
    return()
  endif()
endmacro()

function(gentest_discover_tests_impl)
  set(options "")
  set(oneValueArgs
    TEST_EXECUTABLE
    TEST_SUPERVISOR
    TEST_WORKING_DIR
    TEST_PREFIX
    TEST_SUFFIX
    TEST_FILTER
    TEST_FAIL_ON_EMPTY
    TEST_LIST
    CTEST_FILE
    TEST_DISCOVERY_TIMEOUT
    DEATH_TIMEOUT_MS
    DEATH_INACTIVITY_MS
    # The following are all multi-value arguments in gentest_discover_tests(),
    # but are each passed as a single argument to preserve escaping.
    TEST_EXTRA_ARGS
    TEST_DISCOVERY_EXTRA_ARGS
    TEST_PROPERTIES
    TEST_EXECUTOR
    DEATH_EXPECT_SUBSTRING
  )
  set(multiValueArgs "")
  cmake_parse_arguments(PARSE_ARGV 0 arg "${options}" "${oneValueArgs}" "${multiValueArgs}")

  set(prefix "${arg_TEST_PREFIX}")
  set(suffix "${arg_TEST_SUFFIX}")
  set(death_prefix "death/")
  set(death_suffix "")
  set(script)
  set(tests)
  string(RANDOM LENGTH 16 ALPHABET 0123456789abcdef nonce)
  set(pending_file "${arg_CTEST_FILE}.${nonce}.tmp")

  if(NOT EXISTS "${arg_TEST_EXECUTABLE}")
    message(FATAL_ERROR "Specified test executable does not exist: '${arg_TEST_EXECUTABLE}'")
  endif()

  set(launcher_args "")
  if(NOT "${arg_TEST_EXECUTOR}" STREQUAL "")
    list(JOIN arg_TEST_EXECUTOR "]==] [==[" launcher_args)
    set(launcher_args "[==[${launcher_args}]==]")
  endif()

  set(discovery_extra_args "")
  if(NOT "${arg_TEST_DISCOVERY_EXTRA_ARGS}" STREQUAL "")
    list(JOIN arg_TEST_DISCOVERY_EXTRA_ARGS "]==] [==[" discovery_extra_args)
    set(discovery_extra_args "[==[${discovery_extra_args}]==]")
  endif()

  if("${arg_TEST_DISCOVERY_TIMEOUT}" STREQUAL "")
    set(arg_TEST_DISCOVERY_TIMEOUT 5)
  endif()

  cmake_language(EVAL CODE
    "execute_process(
      COMMAND ${launcher_args} [==[${arg_TEST_EXECUTABLE}]==] --list-json ${discovery_extra_args}
      WORKING_DIRECTORY [==[${arg_TEST_WORKING_DIR}]==]
      TIMEOUT ${arg_TEST_DISCOVERY_TIMEOUT}
      OUTPUT_VARIABLE output
      ERROR_VARIABLE error_output
      ENCODING UTF8
      RESULT_VARIABLE result
    )"
  )
  if(NOT result EQUAL 0)
    string(REPLACE "\n" "\n    " output "${output}")
    string(REPLACE "\n" "\n    " error_output "${error_output}")
    if(arg_TEST_EXECUTOR)
      set(path "${arg_TEST_EXECUTOR} ${arg_TEST_EXECUTABLE}")
    else()
      set(path "${arg_TEST_EXECUTABLE}")
    endif()
    message(FATAL_ERROR
      "Error running test executable.\n"
      "  Path: '${path}'\n"
      "  Working directory: '${arg_TEST_WORKING_DIR}'\n"
      "  Result: ${result}\n"
      "  Command: --list-json\n"
      "  Stdout:\n"
      "    ${output}\n"
      "  Stderr:\n"
      "    ${error_output}\n"
    )
  endif()

  set(filter_regex "")
  if(NOT "${arg_TEST_FILTER}" STREQUAL "")
    _gentest_wildcard_to_regex(filter_regex "${arg_TEST_FILTER}")
  endif()

  # ARRAY_SPLIT keeps each record intact, including brackets and semicolons
  # in names. Older CMake versions can extract one object at a time.
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 4.5)
    string(JSON entries ERROR_VARIABLE json_error ARRAY_SPLIT "${output}")
  else()
    string(JSON inventory_type ERROR_VARIABLE json_error TYPE "${output}")
    if(NOT inventory_type STREQUAL "ARRAY")
      message(FATAL_ERROR "Invalid gentest inventory: expected a JSON array")
      return()
    endif()
    string(JSON case_count ERROR_VARIABLE json_error LENGTH "${output}")
    set(entries)
    if(json_error STREQUAL "NOTFOUND" AND case_count GREATER 0)
      math(EXPR last "${case_count} - 1")
      foreach(index RANGE ${last})
        list(APPEND entries "${index}")
      endforeach()
    endif()
  endif()

  if(NOT json_error STREQUAL "NOTFOUND")
    message(FATAL_ERROR "Invalid gentest inventory: ${json_error}")
    return()
  endif()

  set(registered_count 0)
  foreach(entry IN LISTS entries)
    if(CMAKE_VERSION VERSION_LESS 4.5)
      # GET unwraps JSON strings, so reject double-encoded objects first.
      string(JSON entry_type ERROR_VARIABLE json_error TYPE "${output}" ${entry})
      if(NOT entry_type STREQUAL "OBJECT")
        file(REMOVE "${pending_file}")
        message(FATAL_ERROR "Invalid gentest inventory: expected an object at index ${entry}")
        return()
      endif()
      string(JSON entry GET "${output}" ${entry})
    endif()
    _gentest_inventory_field(case_id GET name)
    _gentest_inventory_field(skipped GET skipped)
    _gentest_inventory_field(tag_count LENGTH tags)
    _gentest_inventory_field(is_death GET is_death)
    if((is_death AND skipped) OR (filter_regex AND NOT case_id MATCHES "${filter_regex}"))
      continue()
    endif()
    math(EXPR registered_count "${registered_count} + 1")

    if(is_death)
      if(NOT EXISTS "${arg_TEST_SUPERVISOR}" OR IS_DIRECTORY "${arg_TEST_SUPERVISOR}")
        file(REMOVE "${pending_file}")
        message(FATAL_ERROR
          "gentest_discover_tests: death case '${case_id}' requires a host gentest_supervise executable. "
          "Set GENTEST_SUPERVISE_EXECUTABLE to its path.")
        return()
      endif()
      set(testname "${prefix}${death_prefix}${case_id}${death_suffix}${suffix}")
    else()
      set(testname "${prefix}${case_id}${suffix}")
    endif()

    # The host supervisor wraps the entire target command, including any launcher or emulator.
    string(APPEND script "add_test(")
    _gentest_append_args("${testname}")
    if(is_death)
      _gentest_append_args("${arg_TEST_SUPERVISOR}" --case "${case_id}" --skip-missing)
      if(NOT "${arg_DEATH_EXPECT_SUBSTRING}" STREQUAL "")
        _gentest_append_args(--expect "${arg_DEATH_EXPECT_SUBSTRING}")
      endif()
      if(NOT "${arg_DEATH_TIMEOUT_MS}" STREQUAL "")
        _gentest_append_args(--timeout-ms "${arg_DEATH_TIMEOUT_MS}")
      endif()
      if(NOT "${arg_DEATH_INACTIVITY_MS}" STREQUAL "")
        _gentest_append_args(--inactivity-ms "${arg_DEATH_INACTIVITY_MS}")
      endif()
      _gentest_append_args(--)
    endif()
    foreach(arg IN LISTS arg_TEST_EXECUTOR)
      _gentest_append_args("${arg}")
    endforeach()
    _gentest_append_args("${arg_TEST_EXECUTABLE}")
    if(NOT is_death)
      _gentest_append_args("--gentest-run-exact=${case_id}" --skip-return-code=77)
    endif()
    foreach(arg IN LISTS arg_TEST_EXTRA_ARGS)
      _gentest_append_args("${arg}")
    endforeach()
    string(APPEND script ")\n")

    string(APPEND script "set_tests_properties(")
    _gentest_append_args("${testname}" PROPERTIES WORKING_DIRECTORY "${arg_TEST_WORKING_DIR}" SKIP_RETURN_CODE 77)
    foreach(arg IN LISTS arg_TEST_PROPERTIES)
      _gentest_append_args("${arg}")
    endforeach()
    string(APPEND script ")\n")

    # CTest accumulates LABELS across set_tests_properties calls. Emit each tag
    # separately to preserve caller labels and literal semicolons/brackets.
    set(tag_index 0)
    while(tag_index LESS tag_count)
      _gentest_inventory_field(tag GET tags ${tag_index})
      if(NOT "${tag}" STREQUAL "")
        string(REPLACE [[;]] [[\;]] tag "${tag}")
        _gentest_add_command(set_tests_properties "${testname}" PROPERTIES LABELS "${tag}")
      endif()
      math(EXPR tag_index "${tag_index} + 1")
    endwhile()

    # CMake lists cannot represent unmatched brackets or trailing backslashes.
    # These cases are still registered and can be selected by CTest directly.
    string(FIND "${testname}" "[" open_bracket)
    string(FIND "${testname}" "]" close_bracket)
    if(open_bracket EQUAL -1 AND close_bracket EQUAL -1 AND NOT testname MATCHES "\\\\$")
      string(REPLACE [[;]] [[\;]] _testname_escaped "${testname}")
      list(APPEND tests "${_testname_escaped}")
    endif()
    string(LENGTH "${script}" script_len)
    if(script_len GREATER "50000")
      file(APPEND "${pending_file}" "${script}")
      set(script "")
    endif()
  endforeach()
  if(arg_TEST_FAIL_ON_EMPTY AND registered_count EQUAL 0)
    message(FATAL_ERROR
      "gentest_discover_tests: no cases registered for '${arg_TEST_EXECUTABLE}' (TEST_FILTER='${arg_TEST_FILTER}'); FAIL_ON_EMPTY is enabled")
  endif()
  _gentest_add_command(set "${arg_TEST_LIST}" "${tests}")

  # Publish only a fully validated inventory, even with concurrent CTest invocations.
  file(APPEND "${pending_file}" "${script}")
  file(RENAME "${pending_file}" "${arg_CTEST_FILE}" RESULT result)
  if(NOT result STREQUAL "0")
    file(REMOVE "${pending_file}")
    message(FATAL_ERROR "Cannot publish '${arg_CTEST_FILE}': ${result}")
  endif()
endfunction()

if(CMAKE_SCRIPT_MODE_FILE)
  gentest_discover_tests_impl(
    TEST_EXECUTABLE "${TEST_EXECUTABLE}"
    TEST_SUPERVISOR "${TEST_SUPERVISOR}"
    TEST_EXECUTOR "${TEST_EXECUTOR}"
    TEST_WORKING_DIR "${TEST_WORKING_DIR}"
    TEST_PREFIX "${TEST_PREFIX}"
    TEST_SUFFIX "${TEST_SUFFIX}"
    TEST_FILTER "${TEST_FILTER}"
    TEST_FAIL_ON_EMPTY "${TEST_FAIL_ON_EMPTY}"
    TEST_LIST "${TEST_LIST}"
    CTEST_FILE "${CTEST_FILE}"
    TEST_DISCOVERY_TIMEOUT "${TEST_DISCOVERY_TIMEOUT}"
    TEST_EXTRA_ARGS "${TEST_EXTRA_ARGS}"
    TEST_DISCOVERY_EXTRA_ARGS "${TEST_DISCOVERY_EXTRA_ARGS}"
    TEST_PROPERTIES "${TEST_PROPERTIES}"
    DEATH_EXPECT_SUBSTRING "${DEATH_EXPECT_SUBSTRING}"
    DEATH_TIMEOUT_MS "${DEATH_TIMEOUT_MS}"
    DEATH_INACTIVITY_MS "${DEATH_INACTIVITY_MS}"
  )
endif()
]====])
    string(CONFIGURE "${_gentest_script_content}" _gentest_script_content @ONLY)
    file(WRITE "${_gentest_add_tests_script}" "${_gentest_script_content}")

    set(${out_script} "${_gentest_add_tests_script}" PARENT_SCOPE)
endfunction()

function(gentest_discover_tests target)
    set(options FAIL_ON_EMPTY)
    set(one_value_args
        TEST_PREFIX
        TEST_SUFFIX
        TEST_FILTER
        WORKING_DIRECTORY
        TEST_LIST
        DISCOVERY_TIMEOUT
        DISCOVERY_MODE
        DEATH_EXPECT_SUBSTRING
        DEATH_TIMEOUT_MS
        DEATH_INACTIVITY_MS)
    set(multi_value_args EXTRA_ARGS DISCOVERY_EXTRA_ARGS PROPERTIES)
    set(_gentest_discover_keyword_args ${options} ${one_value_args} ${multi_value_args})
    set(_gentest_in_multi_value_arg FALSE)
    list(LENGTH ARGN _gentest_arg_count)
    set(_gentest_arg_idx 0)
    while(_gentest_arg_idx LESS _gentest_arg_count)
        list(GET ARGN ${_gentest_arg_idx} _gentest_arg)

        if(_gentest_in_multi_value_arg)
            list(FIND _gentest_discover_keyword_args "${_gentest_arg}" _gentest_known_arg_idx)
            if(_gentest_known_arg_idx EQUAL -1)
                math(EXPR _gentest_arg_idx "${_gentest_arg_idx} + 1")
                continue()
            endif()
            set(_gentest_in_multi_value_arg FALSE)
        endif()

        if(_gentest_arg STREQUAL "EXPECT_SUBSTRING")
            message(FATAL_ERROR
                "gentest_discover_tests: EXPECT_SUBSTRING was removed in gentest 2.0.0; use DEATH_EXPECT_SUBSTRING instead.")
        endif()
        list(FIND multi_value_args "${_gentest_arg}" _gentest_multi_arg_idx)
        if(NOT _gentest_multi_arg_idx EQUAL -1)
            set(_gentest_in_multi_value_arg TRUE)
            math(EXPR _gentest_arg_idx "${_gentest_arg_idx} + 1")
            continue()
        endif()
        list(FIND one_value_args "${_gentest_arg}" _gentest_one_arg_idx)
        if(NOT _gentest_one_arg_idx EQUAL -1)
            math(EXPR _gentest_arg_idx "${_gentest_arg_idx} + 2")
            continue()
        endif()
        math(EXPR _gentest_arg_idx "${_gentest_arg_idx} + 1")
    endwhile()

    cmake_parse_arguments(PARSE_ARGV 1 GENTEST "${options}" "${one_value_args}" "${multi_value_args}")
    if(GENTEST_UNPARSED_ARGUMENTS)
        message(WARNING "gentest_discover_tests(${target}): ignoring unknown arguments: ${GENTEST_UNPARSED_ARGUMENTS}")
    endif()

    if(NOT TARGET ${target})
        message(FATAL_ERROR "gentest_discover_tests: target '${target}' does not exist")
    endif()

    get_target_property(_gentest_target_type ${target} TYPE)
    if(NOT _gentest_target_type STREQUAL "EXECUTABLE")
        message(FATAL_ERROR "gentest_discover_tests: target '${target}' must be an executable")
    endif()

    if(NOT GENTEST_WORKING_DIRECTORY)
        set(GENTEST_WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}")
    endif()
    if(NOT GENTEST_TEST_LIST)
        set(GENTEST_TEST_LIST ${target}_TESTS)
    endif()
    if(NOT GENTEST_DISCOVERY_TIMEOUT)
        set(GENTEST_DISCOVERY_TIMEOUT 5)
    endif()
    if(NOT GENTEST_DISCOVERY_MODE)
        if(NOT CMAKE_GENTEST_DISCOVER_TESTS_DISCOVERY_MODE)
            set(CMAKE_GENTEST_DISCOVER_TESTS_DISCOVERY_MODE "POST_BUILD")
        endif()
        set(GENTEST_DISCOVERY_MODE ${CMAKE_GENTEST_DISCOVER_TESTS_DISCOVERY_MODE})
    endif()
    get_property(_gentest_has_counter TARGET ${target} PROPERTY GENTEST_DISCOVERED_TEST_COUNTER SET)
    if(_gentest_has_counter)
        get_property(_gentest_counter TARGET ${target} PROPERTY GENTEST_DISCOVERED_TEST_COUNTER)
        math(EXPR _gentest_counter "${_gentest_counter} + 1")
    else()
        set(_gentest_counter 1)
    endif()
    set_property(TARGET ${target} PROPERTY GENTEST_DISCOVERED_TEST_COUNTER ${_gentest_counter})

    get_property(_gentest_is_multi_config GLOBAL PROPERTY GENERATOR_IS_MULTI_CONFIG)
    set(_gentest_ctest_file_base "${CMAKE_CURRENT_BINARY_DIR}/${target}[${_gentest_counter}]")
    set(_gentest_ctest_include_file "${_gentest_ctest_file_base}_include.cmake")
    if(_gentest_is_multi_config)
        set(_gentest_ctest_tests_file "${_gentest_ctest_file_base}_tests-$<CONFIG>.cmake")
    else()
        set(_gentest_ctest_tests_file "${_gentest_ctest_file_base}_tests.cmake")
    endif()

    get_property(_gentest_test_launcher TARGET ${target} PROPERTY TEST_LAUNCHER)
    get_property(_gentest_crosscompiling_emulator TARGET ${target} PROPERTY CROSSCOMPILING_EMULATOR)
    if(_gentest_test_launcher AND _gentest_crosscompiling_emulator)
        set(_gentest_test_executor "${_gentest_test_launcher}" "${_gentest_crosscompiling_emulator}")
    elseif(_gentest_test_launcher)
        set(_gentest_test_executor "${_gentest_test_launcher}")
    elseif(_gentest_crosscompiling_emulator)
        set(_gentest_test_executor "${_gentest_crosscompiling_emulator}")
    else()
        set(_gentest_test_executor "")
    endif()

    _gentest_resolve_supervisor(_gentest_supervisor)
    if(NOT CMAKE_CROSSCOMPILING AND TARGET gentest_supervise AND NOT GENTEST_SUPERVISE_EXECUTABLE)
        add_dependencies(${target} gentest_supervise)
    endif()
    _gentest_write_discover_tests_script(_gentest_add_tests_script)

    if(GENTEST_DISCOVERY_MODE STREQUAL "POST_BUILD")
        add_custom_command(
            TARGET ${target} POST_BUILD
            BYPRODUCTS "${_gentest_ctest_tests_file}"
            COMMAND "${CMAKE_COMMAND}"
                -D "TEST_EXECUTABLE=$<TARGET_FILE:${target}>"
                -D "TEST_SUPERVISOR=${_gentest_supervisor}"
                -D "TEST_EXECUTOR=${_gentest_test_executor}"
                -D "TEST_WORKING_DIR=${GENTEST_WORKING_DIRECTORY}"
                -D "TEST_EXTRA_ARGS=${GENTEST_EXTRA_ARGS}"
                -D "TEST_PROPERTIES=${GENTEST_PROPERTIES}"
                -D "TEST_PREFIX=${GENTEST_TEST_PREFIX}"
                -D "TEST_SUFFIX=${GENTEST_TEST_SUFFIX}"
                -D "TEST_FILTER=${GENTEST_TEST_FILTER}"
                -D "TEST_FAIL_ON_EMPTY=${GENTEST_FAIL_ON_EMPTY}"
                -D "TEST_LIST=${GENTEST_TEST_LIST}"
                -D "CTEST_FILE=${_gentest_ctest_tests_file}"
                -D "TEST_DISCOVERY_TIMEOUT=${GENTEST_DISCOVERY_TIMEOUT}"
                -D "TEST_DISCOVERY_EXTRA_ARGS=${GENTEST_DISCOVERY_EXTRA_ARGS}"
                -D "DEATH_EXPECT_SUBSTRING=${GENTEST_DEATH_EXPECT_SUBSTRING}"
                -D "DEATH_TIMEOUT_MS=${GENTEST_DEATH_TIMEOUT_MS}"
                -D "DEATH_INACTIVITY_MS=${GENTEST_DEATH_INACTIVITY_MS}"
                -P "${_gentest_add_tests_script}"
            VERBATIM
        )

        if(_gentest_is_multi_config)
            file(WRITE "${_gentest_ctest_include_file}"
                "set(_gentest_config_tests_file \"${_gentest_ctest_file_base}_tests-\${CTEST_CONFIGURATION_TYPE}.cmake\")\n"
                "if(EXISTS \"\${_gentest_config_tests_file}\")\n"
                "  include(\"\${_gentest_config_tests_file}\")\n"
                "else()\n"
                "  add_test(${target}_NOT_BUILT ${target}_NOT_BUILT)\n"
                "endif()\n"
                "unset(_gentest_config_tests_file)\n")
        else()
            file(WRITE "${_gentest_ctest_include_file}"
                "if(EXISTS \"${_gentest_ctest_tests_file}\")\n"
                "  include(\"${_gentest_ctest_tests_file}\")\n"
                "else()\n"
                "  add_test(${target}_NOT_BUILT ${target}_NOT_BUILT)\n"
                "endif()\n")
        endif()
    elseif(GENTEST_DISCOVERY_MODE STREQUAL "PRE_TEST")
        set(script)
        _gentest_add_command(gentest_discover_tests_impl
            TEST_EXECUTABLE "$<TARGET_FILE:${target}>"
            TEST_SUPERVISOR "${_gentest_supervisor}"
            TEST_EXECUTOR "${_gentest_test_executor}"
            TEST_WORKING_DIR "${GENTEST_WORKING_DIRECTORY}"
            TEST_EXTRA_ARGS "${GENTEST_EXTRA_ARGS}"
            TEST_PROPERTIES "${GENTEST_PROPERTIES}"
            TEST_PREFIX "${GENTEST_TEST_PREFIX}"
            TEST_SUFFIX "${GENTEST_TEST_SUFFIX}"
            TEST_FILTER "${GENTEST_TEST_FILTER}"
            TEST_FAIL_ON_EMPTY "${GENTEST_FAIL_ON_EMPTY}"
            TEST_LIST "${GENTEST_TEST_LIST}"
            CTEST_FILE "${_gentest_ctest_tests_file}"
            TEST_DISCOVERY_TIMEOUT "${GENTEST_DISCOVERY_TIMEOUT}"
            TEST_DISCOVERY_EXTRA_ARGS "${GENTEST_DISCOVERY_EXTRA_ARGS}"
            DEATH_EXPECT_SUBSTRING "${GENTEST_DEATH_EXPECT_SUBSTRING}"
            DEATH_TIMEOUT_MS "${GENTEST_DEATH_TIMEOUT_MS}"
            DEATH_INACTIVITY_MS "${GENTEST_DEATH_INACTIVITY_MS}")
        string(CONCAT _gentest_ctest_include_content
            "if(EXISTS \"$<TARGET_FILE:${target}>\")" "\n"
            "  if(NOT EXISTS \"${_gentest_ctest_tests_file}\" OR" "\n"
            "     NOT \"${_gentest_ctest_tests_file}\" IS_NEWER_THAN \"$<TARGET_FILE:${target}>\" OR\n"
            "     NOT \"${_gentest_ctest_tests_file}\" IS_NEWER_THAN \"\${CMAKE_CURRENT_LIST_FILE}\")\n"
            "    include([==[${_gentest_add_tests_script}]==])" "\n"
            "${script}"
            "  endif()" "\n"
            "  include(\"${_gentest_ctest_tests_file}\")" "\n"
            "else()" "\n"
            "  add_test(${target}_NOT_BUILT ${target}_NOT_BUILT)" "\n"
            "endif()" "\n"
        )

        if(_gentest_is_multi_config)
            foreach(_gentest_cfg IN LISTS CMAKE_CONFIGURATION_TYPES)
                file(GENERATE
                    OUTPUT "${_gentest_ctest_file_base}_include-${_gentest_cfg}.cmake"
                    CONTENT "${_gentest_ctest_include_content}"
                    CONDITION $<CONFIG:${_gentest_cfg}>
                )
            endforeach()
            file(WRITE "${_gentest_ctest_include_file}"
                "include(\"${_gentest_ctest_file_base}_include-\${CTEST_CONFIGURATION_TYPE}.cmake\")"
            )
        else()
            file(GENERATE
                OUTPUT "${_gentest_ctest_file_base}_include.cmake"
                CONTENT "${_gentest_ctest_include_content}"
            )
            file(WRITE "${_gentest_ctest_include_file}"
                "include(\"${_gentest_ctest_file_base}_include.cmake\")"
            )
        endif()
    else()
        message(FATAL_ERROR "gentest_discover_tests: unknown DISCOVERY_MODE '${GENTEST_DISCOVERY_MODE}'")
    endif()

    set_property(DIRECTORY APPEND PROPERTY TEST_INCLUDE_FILES "${_gentest_ctest_include_file}")
endfunction()
