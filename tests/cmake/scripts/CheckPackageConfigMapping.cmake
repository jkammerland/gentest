# Check which installed configuration each consumer configuration imports. The
# package holds the real gentestConfig.cmake and target files laid out like the
# ones CMake exports, so no compiler is needed.
foreach(_required IN ITEMS SOURCE_DIR BUILD_ROOT)
  if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
    message(FATAL_ERROR "CheckPackageConfigMapping.cmake: ${_required} not set")
  endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckRunOrFail.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")

gentest_find_supported_ninja(_ninja _ninja_reason)
if(NOT _ninja)
  message(FATAL_ERROR "Package configuration mapping check requires Ninja: ${_ninja_reason}")
endif()

set(_work_dir "${BUILD_ROOT}/package_config_mapping")
gentest_remove_fixture_path("${_work_dir}")

set(_consumer_dir "${_work_dir}/consumer")
gentest_fixture_write_file("${_consumer_dir}/CMakeLists.txt" [=[
cmake_minimum_required(VERSION 3.31)
project(package_config_mapping LANGUAGES NONE)
find_package(gentest CONFIG REQUIRED)
file(GENERATE OUTPUT "${CMAKE_BINARY_DIR}/$<CONFIG>.txt" CONTENT "$<TARGET_FILE_NAME:gentest::gentest>")
if(DEFINED CMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO AND NOT EXPECT_USER_MAPPING)
    message(FATAL_ERROR "gentestConfig.cmake leaked its mapping")
endif()
]=])

# Substitute the template as target_install_package does.
set(ARG_EXPORT_NAME gentest)
file(READ "${SOURCE_DIR}/cmake/gentestConfig.cmake.in" _template)
string(REPLACE "@PACKAGE_INIT@" "macro(check_required_components)\nendmacro()" _template "${_template}")

set(_failures "")
function(_gentest_expect_imports name installed)
  cmake_parse_arguments(PARSE_ARGV 2 EXPECT "" "" "IMPORTS;CACHE_ARGS")

  set(_package_dir "${_work_dir}/${name}/package")
  file(CONFIGURE OUTPUT "${_package_dir}/gentestConfig.cmake" CONTENT "${_template}" @ONLY)
  file(WRITE "${_package_dir}/gentestTargets.cmake" [=[
add_library(gentest::gentest STATIC IMPORTED)
file(GLOB _configs "${CMAKE_CURRENT_LIST_DIR}/gentestTargets-*.cmake")
foreach(_file IN LISTS _configs)
  include("${_file}")
endforeach()
]=])
  foreach(_config IN LISTS installed)
    string(TOLOWER "${_config}" _lower)
    string(TOUPPER "${_config}" _upper)
    file(WRITE "${_package_dir}/gentestTargets-${_lower}.cmake"
      "set_property(TARGET gentest::gentest APPEND PROPERTY IMPORTED_CONFIGURATIONS ${_upper})\n"
      "set_property(TARGET gentest::gentest PROPERTY IMPORTED_LOCATION_${_upper} \"/prefix/lib/${_config}\")\n")
  endforeach()

  set(_build_dir "${_work_dir}/${name}/build")
  execute_process(
    COMMAND "${CMAKE_COMMAND}" -G "Ninja Multi-Config" -S "${_consumer_dir}" -B "${_build_dir}"
      "-DCMAKE_MAKE_PROGRAM=${_ninja}"
      "-DCMAKE_CONFIGURATION_TYPES=Debug;Release;RelWithDebInfo;MinSizeRel"
      "-Dgentest_DIR=${_package_dir}"
      ${EXPECT_CACHE_ARGS}
    RESULT_VARIABLE _rc
    OUTPUT_VARIABLE _out
    ERROR_VARIABLE _out)
  if(NOT _rc EQUAL 0)
    string(APPEND _failures "${name}: configure failed\n${_out}\n")
  else()
    foreach(_config _expected IN ZIP_LISTS _consumer_configs EXPECT_IMPORTS)
      file(READ "${_build_dir}/${_config}.txt" _imported)
      if(NOT _expected STREQUAL "ANY" AND NOT _imported STREQUAL _expected)
        string(APPEND _failures "${name}: ${_config} imports '${_imported}', expected '${_expected}'\n")
      endif()
    endforeach()
  endif()
  set(_failures "${_failures}" PARENT_SCOPE)
endfunction()

set(_consumer_configs Release RelWithDebInfo MinSizeRel Debug)
_gentest_expect_imports(debug_only "Debug" IMPORTS Debug Debug Debug Debug)
_gentest_expect_imports(no_build_type "noconfig" IMPORTS noconfig noconfig noconfig noconfig)
_gentest_expect_imports(relwithdebinfo_only "RelWithDebInfo" IMPORTS RelWithDebInfo RelWithDebInfo RelWithDebInfo RelWithDebInfo)
_gentest_expect_imports(debug_and_release "Debug;Release" IMPORTS Release Release Release Debug)
_gentest_expect_imports(debug_and_minsizerel "Debug;MinSizeRel" IMPORTS ANY MinSizeRel MinSizeRel Debug)
_gentest_expect_imports(all "Debug;Release;RelWithDebInfo;MinSizeRel" IMPORTS Release RelWithDebInfo MinSizeRel Debug)
_gentest_expect_imports(user_mapping "Debug;Release" IMPORTS Release Debug Release Debug
  CACHE_ARGS -DCMAKE_MAP_IMPORTED_CONFIG_RELWITHDEBINFO=Debug -DEXPECT_USER_MAPPING=ON)

if(_failures)
  message(FATAL_ERROR "${_failures}")
endif()
