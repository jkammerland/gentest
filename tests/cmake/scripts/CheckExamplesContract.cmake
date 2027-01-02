#[[
  Lightweight contract check for the checked-in beginner examples.

  Package consumer smoke tests prove the installed CMake integration. This
  script keeps the examples and their surrounding docs aligned without adding
  another nested package build to the default test set. Doc checks look for
  links, paths and configure options, not for prose.
]]
if(NOT DEFINED SOURCE_DIR)
  message(FATAL_ERROR "CheckExamplesContract.cmake: SOURCE_DIR not set")
endif()

set(_examples_cmake "${SOURCE_DIR}/examples/CMakeLists.txt")
set(_examples_readme "${SOURCE_DIR}/examples/README.md")
set(_readme "${SOURCE_DIR}/README.md")
set(_macos_doc "${SOURCE_DIR}/docs/install/macos.md")
set(_modules_doc "${SOURCE_DIR}/docs/modules.md")

function(_assert_contains file token description)
  file(READ "${file}" _content)
  string(FIND "${_content}" "${token}" _pos)
  if(_pos EQUAL -1)
    message(FATAL_ERROR "${description}: missing '${token}' in ${file}")
  endif()
endfunction()

# The directory names give the learning order. The examples project builds each
# numbered example, and the examples README describes it.
file(GLOB _numbered RELATIVE "${SOURCE_DIR}/examples" "${SOURCE_DIR}/examples/[0-9][0-9]_*")
list(SORT _numbered)
list(LENGTH _numbered _numbered_count)
if(_numbered_count LESS 2)
  message(FATAL_ERROR "No numbered examples found in ${SOURCE_DIR}/examples")
endif()
set(_position 0)
foreach(_example IN LISTS _numbered)
  string(SUBSTRING "${_example}" 0 2 _number)
  math(EXPR _number "1${_number} - 100")
  if(NOT _number EQUAL _position)
    message(FATAL_ERROR "Expected example number ${_position}, found ${_example}")
  endif()
  math(EXPR _position "${_position} + 1")

  _assert_contains("${_examples_cmake}" "add_example(${_example}" "examples project")
  _assert_contains("${_examples_readme}" "](${_example}/)" "examples README")

  # Every example is also a project of its own.
  set(_example_cmake "${SOURCE_DIR}/examples/${_example}/CMakeLists.txt")
  if(_example STREQUAL "14_udp_relay")
    set(_package "find_package(gentest CONFIG REQUIRED COMPONENTS UdpNetwork)")
  else()
    set(_package "find_package(gentest CONFIG REQUIRED)")
  endif()
  foreach(_token IN ITEMS "project(" "include(CTest)" "${_package}")
    _assert_contains("${_example_cmake}" "${_token}" "standalone example")
  endforeach()
endforeach()

# An older installed gentest may lack what the examples show.
file(STRINGS "${SOURCE_DIR}/CMakeLists.txt" _version REGEX "^    VERSION [0-9.]+$" LIMIT_COUNT 1)
if(NOT _version MATCHES "([0-9]+\\.[0-9]+)\\.[0-9]+")
  message(FATAL_ERROR "No project version found in ${SOURCE_DIR}/CMakeLists.txt")
endif()
_assert_contains("${_examples_cmake}" "set(udp_component COMPONENTS UdpNetwork)" "UDP example requirement")
_assert_contains("${_examples_cmake}" "FIND_PACKAGE_ARGS ${CMAKE_MATCH_1} CONFIG \${udp_component})" "examples project")

foreach(_build_file IN ITEMS bazel/BUILD.bazel meson/meson.build xmake/xmake.lua)
  if(NOT EXISTS "${SOURCE_DIR}/examples/${_build_file}")
    message(FATAL_ERROR "Missing build system example: examples/${_build_file}")
  endif()
  get_filename_component(_build_system "${_build_file}" DIRECTORY)
  _assert_contains("${_examples_readme}" "](${_build_system}/)" "examples README")
endforeach()

foreach(_token IN ITEMS
    "](examples/00_hello)"
    "](examples/01_hello_source_file)"
    "](examples/10_hello_modules)"
    "](examples/README.md")
  _assert_contains("${_readme}" "${_token}" "README examples contract")
endforeach()

foreach(_token IN ITEMS
    "clang-scan-deps"
    "LLVM_DIR"
    "Clang_DIR"
    "gentest_INSTALL=ON"
    "GENTEST_ENABLE_PUBLIC_MODULES=ON")
  _assert_contains("${_macos_doc}" "${_token}" "macOS install doc contract")
endforeach()

foreach(_token IN ITEMS
    "EXPECT_EQ"
    "GENTEST_ENABLE_PUBLIC_MODULES=AUTO")
  _assert_contains("${_modules_doc}" "${_token}" "modules doc contract")
endforeach()
