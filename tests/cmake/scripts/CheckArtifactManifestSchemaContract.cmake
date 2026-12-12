cmake_minimum_required(VERSION 3.31)

if(NOT DEFINED SCHEMA)
  message(FATAL_ERROR "CheckArtifactManifestSchemaContract.cmake: SCHEMA not set")
endif()

file(READ "${SCHEMA}" _schema_json)
string(JSON _variants GET "${_schema_json}" properties artifacts items oneOf)
string(JSON _count LENGTH "${_variants}")
math(EXPR _last "${_count} - 1")

# Identify variants by their public discriminator, independent of schema order.
set(_expected cxx-header-declaration-registration cxx-module-implementation cxx-module-importer-registration)
foreach(_index RANGE 0 ${_last})
  string(JSON _variant GET "${_variants}" ${_index})
  string(JSON _kind GET "${_variant}" properties compile_as const)
  if(NOT _kind IN_LIST _expected)
    message(FATAL_ERROR "Unexpected or duplicate artifact kind: ${_kind}")
  endif()
  list(REMOVE_ITEM _expected "${_kind}")

  string(JSON _required GET "${_variant}" required)
  foreach(_field IN ITEMS generated_include_dirs generated_headers)
    string(FIND "${_required}" "\"${_field}\"" _position)

    # Header registration emits only a source, so neither field is allowed.
    if(_kind STREQUAL "cxx-header-declaration-registration")
      string(JSON _extra GET "${_variant}" additionalProperties)
      string(JSON _type ERROR_VARIABLE _error TYPE "${_variant}" properties "${_field}")
      if(_extra OR NOT _error OR _position GREATER_EQUAL 0)
        message(FATAL_ERROR "${_kind} must forbid ${_field}")
      endif()
      continue()
    endif()

    # Each module artifact requires one header and its include directory.
    string(JSON _property GET "${_variant}" properties "${_field}")
    string(JSON _type GET "${_property}" type)
    string(JSON _min GET "${_property}" minItems)
    string(JSON _max GET "${_property}" maxItems)
    if(_position EQUAL -1 OR NOT _type STREQUAL "array" OR NOT _min STREQUAL "1" OR NOT _max STREQUAL "1")
      message(FATAL_ERROR "${_kind} must require exactly one entry in ${_field}")
    endif()
  endforeach()
endforeach()

if(_expected)
  message(FATAL_ERROR "Missing artifact kinds: ${_expected}")
endif()
