# Codegen regression fixtures build in-tree against the main runtime and the
# in-tree gentest_codegen. A construct that codegen mishandles fails the main
# test build; each test below then runs the fixture binary and checks what it
# registered.
function(_gentest_add_codegen_regression target fixture)
    set(options TESTS)
    set(one_value_args MOCK_HEADER)
    set(multi_value_args SOURCES)
    cmake_parse_arguments(PARSE_ARGV 2 _gentest_cgr "${options}" "${one_value_args}" "${multi_value_args}")

    set(_gentest_cgr_dir "${CMAKE_CURRENT_SOURCE_DIR}/codegen_regressions/${fixture}")
    list(TRANSFORM _gentest_cgr_SOURCES PREPEND "${_gentest_cgr_dir}/")
    add_executable(${target} ${_gentest_cgr_SOURCES})
    target_compile_features(${target} PRIVATE cxx_std_20)
    target_include_directories(${target} PRIVATE "${_gentest_cgr_dir}")
    if(_gentest_cgr_MOCK_HEADER)
        gentest_add_mocks(${target}_mocks
            DEFS
                "${_gentest_cgr_dir}/mock_defs.hpp"
            OUTPUT_DIR "${CMAKE_CURRENT_BINARY_DIR}/generated/${target}_mocks"
            HEADER_NAME "public/${_gentest_cgr_MOCK_HEADER}")
        gentest_link_mocks(${target} PRIVATE ${target}_mocks)
    endif()
    if(_gentest_cgr_TESTS)
        target_link_libraries(${target} PRIVATE gentest::gentest_main)
        gentest_attach_codegen(${target})
    endif()
    add_dependencies(gentest_test_suites ${target})
endfunction()

_gentest_add_codegen_regression(gentest_cgr_template_template_scope_bindings template_template_scope_bindings
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_template_template_scope_bindings_builds
    PROG gentest_cgr_template_template_scope_bindings
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_template_template_scope_bindings.list)
set_property(TEST gentest_codegen_template_template_scope_bindings_builds APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_mock_defaulted_template_ctor mock_defaulted_template_ctor
    TESTS
    MOCK_HEADER defaulted_template_ctor_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_mock_defaulted_template_ctor_builds
    PROG gentest_cgr_mock_defaulted_template_ctor
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_mock_defaulted_template_ctor.list)
set_property(TEST gentest_codegen_mock_defaulted_template_ctor_builds APPEND PROPERTY LABELS "codegen")

gentest_add_fixture_prefix_test(
    MODULES
    gentest_codegen_module_cpp_source_builds
    ${PROJECT_SOURCE_DIR}/tests/cmake/module_cpp_source
    ${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCmakeFixtureBuild.cmake
    cmake
    -DGENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}
    -DTARGET_NAME=cpp_source_module_tests
    -DEXPECT_PUBLIC_MODULES=${_gentest_expect_public_modules}
    -DBUILD_CONFIG=${_gentest_fixture_build_config})
set_property(TEST gentest_codegen_module_cpp_source_builds APPEND PROPERTY LABELS "codegen;modules")

_gentest_add_codegen_regression(gentest_cgr_mock_template_template_pack_direct_expect mock_template_template_pack_direct_expect
    MOCK_HEADER template_template_pack_direct_expect_mocks.hpp
    SOURCES main.cpp)
gentest_add_check_exit_code(
    NAME gentest_codegen_mock_template_template_pack_direct_expect_runs
    PROG gentest_cgr_mock_template_template_pack_direct_expect
    EXPECT_RC 0)
set_property(TEST gentest_codegen_mock_template_template_pack_direct_expect_runs APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_mock_unnamed_template_template mock_unnamed_template_template
    TESTS
    MOCK_HEADER mock_unnamed_template_template_mocks.hpp
    SOURCES cases.cpp cases.hpp)
# The case calls the mock without an expectation; only its registration is checked.
gentest_add_check_counts(
    NAME gentest_codegen_mock_unnamed_template_template_builds
    PROG gentest_cgr_mock_unnamed_template_template
    LIST
    CASES 1)
set_property(TEST gentest_codegen_mock_unnamed_template_template_builds APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_mock_defaulted_template_ctor_macro mock_defaulted_template_ctor_macro
    TESTS
    MOCK_HEADER defaulted_template_ctor_macro_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_mock_defaulted_template_ctor_macro_builds
    PROG gentest_cgr_mock_defaulted_template_ctor_macro
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_mock_defaulted_template_ctor_macro.list)
set_property(TEST gentest_codegen_mock_defaulted_template_ctor_macro_builds APPEND PROPERTY LABELS "codegen")

# traits.cpp static_asserts the generated constructor's noexcept trait, so the
# check is the build itself; its main() calls the mock outside a test context.
_gentest_add_codegen_regression(gentest_cgr_mock_template_template_ctor_traits mock_template_template_ctor_traits
    MOCK_HEADER template_template_ctor_traits_mocks.hpp
    SOURCES traits.cpp)
add_test(NAME gentest_codegen_mock_template_template_ctor_traits_builds
    COMMAND ${CMAKE_COMMAND} -E sha256sum $<TARGET_FILE:gentest_cgr_mock_template_template_ctor_traits>)
set_tests_properties(gentest_codegen_mock_template_template_ctor_traits_builds PROPERTIES LABELS "cmake;codegen")

# Native mock runtime and generated-mock shape regressions. The fixtures build
# with the main test build; the checks run their cases.
_gentest_add_codegen_regression(gentest_cgr_mock_method_identity mock_method_identity
    TESTS
    MOCK_HEADER mock_method_identity_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_method_identity_runs
    PROG gentest_cgr_mock_method_identity
    PASS 3 FAIL 0 SKIP 0)
gentest_add_check_death(
    NAME gentest_codegen_mock_method_identity_foreign_signature
    PROG gentest_cgr_mock_method_identity
    REQUIRED_SUBSTRING "was configured for a different method signature"
    ARGS --include-death --run=fixture/mock_method_identity/foreign_signature_death)

_gentest_add_codegen_regression(gentest_cgr_mock_generated_shapes mock_generated_shapes
    TESTS
    MOCK_HEADER mock_generated_shapes_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_generated_shapes_runs
    PROG gentest_cgr_mock_generated_shapes
    PASS 4 FAIL 0 SKIP 0)

_gentest_add_codegen_regression(gentest_cgr_mock_argument_shapes mock_argument_shapes
    TESTS
    MOCK_HEADER mock_argument_shapes_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_argument_shapes_runs
    PROG gentest_cgr_mock_argument_shapes
    PASS 5 FAIL 0 SKIP 0)
gentest_add_check_death(
    NAME gentest_codegen_mock_argument_shapes_text_mismatch
    PROG gentest_cgr_mock_argument_shapes
    REQUIRED_SUBSTRING "argument[0] mismatch for ::fixture::Text::label: expected \"expected\", got \"actual\""
    ARGS --include-death --run=fixture/mock_argument_shapes/text_mismatch_death)
gentest_add_check_death(
    NAME gentest_codegen_mock_argument_shapes_owned_pointer_mismatch
    PROG gentest_cgr_mock_argument_shapes
    REQUIRED_SUBSTRINGS "argument[0] mismatch for ::fixture::Pointers::share: expected " ", got nullptr"
    ARGS --include-death --run=fixture/mock_argument_shapes/owned_pointer_mismatch_death)
# An expected value that its parameter cannot hold must not match an equally truncated argument.
gentest_add_check_death(
    NAME gentest_codegen_mock_argument_shapes_unrepresentable_values
    PROG gentest_cgr_mock_argument_shapes
    REQUIRED_SUBSTRINGS
        "16 issue(s)"
        "argument[0] of byte cannot hold the expected value 300 (expectation at "
        "argument[0] of byte cannot hold the expected value -1"
        "argument[0] of word cannot hold the expected value 5000000000"
        "argument[0] of word cannot hold the expected value 1.5"
        "argument[0] of word cannot hold the expected value 1e+30"
        "argument[0] of flag cannot hold the expected value 2"
        "argument[0] of single cannot hold the expected value 16777217"
        "argument[0] mismatch for ::fixture::Scalars::byte: expected 300, got 44"
    ARGS --include-death --run=fixture/mock_argument_shapes/unrepresentable_values_death)

_gentest_add_codegen_regression(gentest_cgr_mock_actions_results mock_actions_results
    TESTS
    MOCK_HEADER mock_actions_results_mocks.hpp
    SOURCES cases.cpp cases.hpp)
gentest_add_check_counts(
    NAME gentest_codegen_mock_actions_results_runs
    PROG gentest_cgr_mock_actions_results
    PASS 9 FAIL 0 SKIP 0)
# A call that cannot produce a result terminates; the reason must be printed first.
gentest_add_check_death(
    NAME gentest_codegen_mock_actions_results_reference_without_action
    PROG gentest_cgr_mock_actions_results
    REQUIRED_SUBSTRING "gentest: no action is configured for ::fixture::Factory::slot, and no result can be produced: the method returns a reference"
    ARGS --include-death --run=fixture/mock_actions_results/reference_without_action_death)
gentest_add_check_death(
    NAME gentest_codegen_mock_actions_results_unexpected_reference_call
    PROG gentest_cgr_mock_actions_results
    REQUIRED_SUBSTRING "gentest: unexpected call to ::fixture::Factory::slot, and no result can be produced: the method returns a reference"
    ARGS --include-death --run=fixture/mock_actions_results/unexpected_reference_call_death)
gentest_add_check_death(
    NAME gentest_codegen_mock_actions_results_unexpected_value_call
    PROG gentest_cgr_mock_actions_results
    REQUIRED_SUBSTRING "gentest: unexpected call to ::fixture::Factory::make_token, and no result can be produced: the method returns a type that is not default-constructible"
    ARGS --include-death --run=fixture/mock_actions_results/unexpected_value_call_death)
set_property(TEST
    gentest_codegen_mock_method_identity_runs
    gentest_codegen_mock_method_identity_foreign_signature
    gentest_codegen_mock_generated_shapes_runs
    gentest_codegen_mock_argument_shapes_runs
    gentest_codegen_mock_argument_shapes_text_mismatch
    gentest_codegen_mock_argument_shapes_owned_pointer_mismatch
    gentest_codegen_mock_argument_shapes_unrepresentable_values
    gentest_codegen_mock_actions_results_runs
    gentest_codegen_mock_actions_results_reference_without_action
    gentest_codegen_mock_actions_results_unexpected_reference_call
    gentest_codegen_mock_actions_results_unexpected_value_call
    APPEND PROPERTY LABELS "codegen")

# The deleted declaration must not be registered.
_gentest_add_codegen_regression(gentest_cgr_deleted_annotated_case deleted_annotated_case
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_deleted_annotated_case_builds
    PROG gentest_cgr_deleted_annotated_case
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_deleted_annotated_case.list)
set_property(TEST gentest_codegen_deleted_annotated_case_builds APPEND PROPERTY LABELS "codegen")

_gentest_add_codegen_regression(gentest_cgr_member_operator_template_keyword member_operator_template_keyword
    TESTS
    SOURCES cases.cpp cases.hpp)
gentest_add_check_inventory(
    NAME gentest_codegen_member_operator_template_keyword_builds
    PROG gentest_cgr_member_operator_template_keyword
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_member_operator_template_keyword.list)
set_property(TEST gentest_codegen_member_operator_template_keyword_builds APPEND PROPERTY LABELS "codegen")

# Constructs from the discovery/render review: reference returns of
# non-copyable and abstract types, a global-namespace fixture type, fixture
# parameters typed by bound template parameters, member templates with
# qualified template arguments, escaped string parameters and literal axes.
_gentest_add_codegen_regression(gentest_cgr_discovery_render_regressions discovery_render_regressions
    TESTS
    SOURCES cases.cpp cases.hpp)
# A generated value must not trip the conversion warnings of the target.
target_compile_options(gentest_cgr_discovery_render_regressions PRIVATE
    $<$<CXX_COMPILER_ID:Clang,AppleClang>:-Werror=implicit-float-conversion>
    $<$<CXX_COMPILER_ID:GNU>:-Werror=float-conversion>)
gentest_add_check_inventory(
    NAME gentest_codegen_discovery_render_regressions_builds
    PROG gentest_cgr_discovery_render_regressions
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_discovery_render_regressions.list)
set_property(TEST gentest_codegen_discovery_render_regressions_builds APPEND PROPERTY LABELS "codegen")

gentest_add_cmake_script_test(
    NAME gentest_codegen_check_cmake_fixture_build_build_config
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCmakeFixtureBuild.cmake"
    DEFINES
        "PROG=${_gentest_codegen_prog}"
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/cmake_fixture_build_config_check"
        "GENTEST_SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "SOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}/cmake/cmake_fixture_build_config"
        "TARGET_NAME=cmake_fixture_build_config"
        "GENERATOR=Ninja Multi-Config"
        "BUILD_CONFIG=Release"
        "C_COMPILER=${CMAKE_C_COMPILER}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}")
set_property(TEST gentest_codegen_check_cmake_fixture_build_build_config APPEND PROPERTY LABELS "cmake;codegen")

# Config-dependent target and source compile definitions must reach codegen for
# the active configuration only; cases.hpp/cases.cpp #error if both are seen.
set(_gentest_cgr_genex_dir "${CMAKE_CURRENT_SOURCE_DIR}/codegen_regressions/genex_compile_definitions")
_gentest_add_codegen_regression(gentest_cgr_genex_compile_definitions genex_compile_definitions
    SOURCES cases.cpp cases.hpp)
target_link_libraries(gentest_cgr_genex_compile_definitions PRIVATE gentest::gentest_main)
target_compile_definitions(gentest_cgr_genex_compile_definitions PRIVATE
    $<$<CONFIG:Debug>:GENTEST_TARGET_DEBUG=1>
    $<$<CONFIG:Release>:GENTEST_TARGET_RELEASE=1>)
set_source_files_properties(${_gentest_cgr_genex_dir}/cases.cpp PROPERTIES
    COMPILE_DEFINITIONS "$<$<CONFIG:Debug>:GENTEST_SOURCE_DEBUG=1>;$<$<CONFIG:Release>:GENTEST_SOURCE_RELEASE=1>")
set(_gentest_cgr_genex_clang_args -std=c++20 "-I${PROJECT_SOURCE_DIR}/include")
gentest_append_public_dependency_include_args(_gentest_cgr_genex_clang_args "${CMAKE_BINARY_DIR}")
gentest_attach_codegen(gentest_cgr_genex_compile_definitions
    SOURCES ${_gentest_cgr_genex_dir}/cases.cpp
    CLANG_ARGS ${_gentest_cgr_genex_clang_args})
gentest_add_check_inventory(
    NAME gentest_codegen_genex_compile_definitions
    PROG gentest_cgr_genex_compile_definitions
    EXPECTED_LIST_FILE ${CMAKE_CURRENT_SOURCE_DIR}/expected/codegen_genex_compile_definitions.list)
set_property(TEST gentest_codegen_genex_compile_definitions APPEND PROPERTY LABELS "codegen")
unset(_gentest_cgr_genex_dir)
unset(_gentest_cgr_genex_clang_args)


gentest_add_cmake_script_test(
    NAME gentest_codegen_template_option_removed
    NO_EMULATOR
    PROG ${_gentest_codegen_prog}
    SCRIPT "${PROJECT_SOURCE_DIR}/tests/cmake/scripts/CheckCodegenTemplateOptionRemoved.cmake"
    DEFINES
        "PROG=${_gentest_codegen_prog}"
        "BUILD_ROOT=${CMAKE_BINARY_DIR}/template_option_removed_check"
        "SOURCE_DIR=${PROJECT_SOURCE_DIR}"
        "CXX_COMPILER=${CMAKE_CXX_COMPILER}")
set_property(TEST gentest_codegen_template_option_removed APPEND PROPERTY LABELS "cmake;codegen")

unset(_gentest_fixture_build_config)
