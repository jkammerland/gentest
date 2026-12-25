# Direct gentest_codegen invocations for discovery/render regressions. Each
# SCENARIO scans one fallback-header slot and checks the tool's exit status,
# its diagnostics and the generated registration source.

# Script mode needs its own policy baseline for operators such as IN_LIST.
cmake_minimum_required(VERSION 3.31)

foreach(_required IN ITEMS BUILD_ROOT GENTEST_SOURCE_DIR PROG SCENARIO)
  if(NOT DEFINED ${_required} OR "${${_required}}" STREQUAL "")
    message(FATAL_ERROR "CheckCodegenDiscoveryRegressions.cmake: ${_required} not set")
  endif()
endforeach()

include("${CMAKE_CURRENT_LIST_DIR}/CheckFixtureWriteHelpers.cmake")
include("${CMAKE_CURRENT_LIST_DIR}/CheckModuleFixtureCommon.cmake")

gentest_resolve_clang_fixture_compilers(_clang _clangxx)
if(NOT _clangxx)
  gentest_skip_test("codegen discovery regressions: host Clang not found")
  return()
endif()

set(_root "${BUILD_ROOT}/${SCENARIO}")
file(REMOVE_RECURSE "${_root}")

# _gentest_cdr_scan(<case> CONTENT <header text> [HEADER <relative path>]
#   [COMPILER [<launcher>] <compiler of the registration source>]
#   [FLAGS <compile-command flags>...] [CODEGEN_ARGS <tool options>...]
#   [CLANG_ARGS <arguments after -->...])
# Sets _rc, _log (stdout + stderr) and _registration in the caller's scope.
function(_gentest_cdr_scan case_name)
  set(one_value_args CONTENT HEADER)
  set(multi_value_args COMPILER FLAGS CODEGEN_ARGS CLANG_ARGS)
  cmake_parse_arguments(PARSE_ARGV 1 CDR "" "${one_value_args}" "${multi_value_args}")
  if(NOT CDR_HEADER)
    set(CDR_HEADER "cases.hpp")
  endif()

  set(_work "${_root}/${case_name}")
  set(_header "${_work}/${CDR_HEADER}")
  set(_registration_path "${_work}/generated/registration.cpp")
  get_filename_component(_header_dir "${_header}" DIRECTORY)
  file(MAKE_DIRECTORY "${_work}/generated" "${_header_dir}")
  gentest_fixture_write_file("${_header}" "${CDR_CONTENT}")
  set(_compiled "${_registration_path}")
  if(NOT CDR_COMPILER)
    set(CDR_COMPILER "${_clangxx}")
    set(_compiled "${_header}")
  endif()
  set(_separator)
  if("--driver-mode=cl" IN_LIST CDR_FLAGS)
    # This driver reads a path such as /Users/me/cases.cpp as its option /U.
    set(_separator --)
  endif()
  gentest_fixture_make_compdb_entry(_entry
    DIRECTORY "${_work}" FILE "${_compiled}"
    ARGUMENTS ${CDR_COMPILER} -std=c++20 ${CDR_FLAGS} -c ${_separator} "${_compiled}")
  gentest_fixture_write_compdb("${_work}/compile_commands.json" "${_entry}")

  set(_clang_args)
  if(CDR_CLANG_ARGS)
    set(_clang_args -- ${CDR_CLANG_ARGS})
  endif()
  execute_process(
    COMMAND "${PROG}" --compdb "${_work}" --host-clang "${_clangxx}"
      --tu-out-dir "${_work}/generated"
      --header-registration-output "${_registration_path}"
      --artifact-manifest "${_work}/generated/manifest.json"
      --scan-slot-kind fallback-header ${CDR_CODEGEN_ARGS} "${_header}" ${_clang_args}
    WORKING_DIRECTORY "${_work}"
    RESULT_VARIABLE _scan_rc OUTPUT_VARIABLE _scan_out ERROR_VARIABLE _scan_err)
  set(_scan_registration "")
  if(EXISTS "${_registration_path}")
    file(READ "${_registration_path}" _scan_registration)
  endif()
  set(_rc "${_scan_rc}" PARENT_SCOPE)
  set(_log "${_scan_out}\n${_scan_err}" PARENT_SCOPE)
  set(_registration "${_scan_registration}" PARENT_SCOPE)
endfunction()

function(_gentest_cdr_expect_success what)
  if(NOT _rc EQUAL 0)
    message(FATAL_ERROR "${what}: gentest_codegen failed unexpectedly (rc=${_rc}).\n${_log}")
  endif()
endfunction()

function(_gentest_cdr_expect_failure what expected_substring)
  if(_rc EQUAL 0)
    message(FATAL_ERROR "${what}: gentest_codegen must fail, but it exited 0.\n${_log}\nRegistration:\n${_registration}")
  endif()
  string(FIND "${_log}" "${expected_substring}" _pos)
  if(_pos EQUAL -1)
    message(FATAL_ERROR "${what}: expected diagnostic '${expected_substring}' not found.\n${_log}")
  endif()
endfunction()

function(_gentest_cdr_expect_registered what)
  foreach(_needle IN LISTS ARGN)
    string(FIND "${_registration}" "${_needle}" _pos)
    if(_pos EQUAL -1)
      message(FATAL_ERROR "${what}: generated registration lacks '${_needle}'.\n${_log}\nRegistration:\n${_registration}")
    endif()
  endforeach()
endfunction()

# Needles must not contain ';' (a CMake list separator).
function(_gentest_cdr_expect_count what needle expected_count)
  string(REPLACE "${needle}" "" _without "${_registration}")
  string(LENGTH "${_registration}" _len_with)
  string(LENGTH "${_without}" _len_without)
  string(LENGTH "${needle}" _len_needle)
  math(EXPR _count "(${_len_with} - ${_len_without}) / ${_len_needle}")
  if(NOT _count EQUAL expected_count)
    message(FATAL_ERROR
      "${what}: expected ${expected_count} occurrence(s) of '${needle}', found ${_count}.\n${_log}\nRegistration:\n${_registration}")
  endif()
endfunction()

function(_gentest_cdr_expect_not_registered what)
  foreach(_needle IN LISTS ARGN)
    string(FIND "${_registration}" "${_needle}" _pos)
    if(NOT _pos EQUAL -1)
      message(FATAL_ERROR "${what}: generated registration must not contain '${_needle}'.\n${_log}\nRegistration:\n${_registration}")
    endif()
  endforeach()
endfunction()

if(SCENARIO STREQUAL "omitted_default_argument")
  _gentest_cdr_scan(gap CONTENT [=[
#pragma once
[[using gentest: test, parameters(last, 9)]]
inline void defaults(int first = 2, int last = 3) {}
]=])
  _gentest_cdr_expect_failure("named axis after default" "cannot bind parameter 'last' after omitted default argument 'first'")
  _gentest_cdr_scan(overloaded CONTENT [=[
#pragma once
void check(int);
[[using gentest: test]]
inline void check(short value = 1) {}
]=])
  _gentest_cdr_expect_failure("overload with omitted default" "an overloaded case requires explicit values for all default arguments")
elseif(SCENARIO STREQUAL "active_header_imports")
  # Changes in nested includes affect later directives, including macros
  # inherited from the compile command. Each inactive case must still register.
  set(_content [=[
#pragma once
#include "config.hpp"
#ifndef ENABLE_CASES
import hidden.by.define;
#endif
#ifdef USE_MODULE
import hidden.by.undef;
#endif
[[gentest::test]] inline void configured_case() {}
]=])
  function(_scan_config case_name expect_import config)
    file(MAKE_DIRECTORY "${_root}/${case_name}")
    file(WRITE "${_root}/${case_name}/config.hpp" "#include \"nested.hpp\"\n")
    file(WRITE "${_root}/${case_name}/nested.hpp" "${config}\n")
    _gentest_cdr_scan("${case_name}" CONTENT "${_content}" FLAGS ${ARGN} CODEGEN_ARGS --quiet-clang)
    if(expect_import)
      _gentest_cdr_expect_failure("${case_name}" "does not support sources with active named-module imports")
    else()
      _gentest_cdr_expect_success("${case_name}")
      _gentest_cdr_expect_registered("${case_name}" "\"configured_case\"")
    endif()

    # Standalone checks should require a dependency scanner only when
    # the same preprocessor conditions actually enable a named import.
    set(_work "${_root}/${case_name}")
    execute_process(
      COMMAND "${CMAKE_COMMAND}" -E env --unset=GENTEST_CODEGEN_CLANG_SCAN_DEPS
        "${PROG}" --check --quiet-clang --compdb "${_work}" --host-clang "${_clangxx}" "${_work}/cases.hpp"
      RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    set(_log "${_out}\n${_err}")
    if(expect_import)
      _gentest_cdr_expect_failure("${case_name} standalone check" "named-module codegen requires clang-scan-deps")
    else()
      _gentest_cdr_expect_success("${case_name} standalone check")
    endif()
  endfunction()

  _scan_config(defined FALSE "#define ENABLE_CASES 1")
  _scan_config(undefined FALSE "#undef USE_MODULE" -DENABLE_CASES -DUSE_MODULE)
  _scan_config(overridden FALSE "#undef USE_MODULE\n#define ENABLE_CASES 1" -UENABLE_CASES -DUSE_MODULE)
  _scan_config(active TRUE "#define ENABLE_CASES 1\n#define USE_MODULE 1" -UUSE_MODULE)
  _scan_config(builtin FALSE [=[
#if __cplusplus < 202002L
#define USE_MODULE 1
#endif
]=] -DENABLE_CASES)

  # A second inclusion toggles the macro back off unless guarded. Exercise
  # both an ordinary repeated include and a guarded recursive include.
  set(_toggle [=[
#ifdef USE_MODULE
#undef USE_MODULE
#else
#define USE_MODULE
#endif
]=])
  foreach(_case IN ITEMS repeated guarded)
    file(MAKE_DIRECTORY "${_root}/${_case}")
    file(WRITE "${_root}/${_case}/toggle.inc" "${_toggle}")
  endforeach()
  _scan_config(repeated FALSE [=[
#include "toggle.inc"
#include "toggle.inc"
]=] -DENABLE_CASES)
  _scan_config(guarded TRUE [=[
#pragma once
#include "nested.hpp"
#include "toggle.inc"
]=] -DENABLE_CASES)
elseif(SCENARIO STREQUAL "quiet_clang_parse_error")
  # --quiet-clang hides warnings, never a translation unit that failed to parse.
  set(_content [=[
#pragma once
#error gentest quiet parse failure
namespace quiet {
[[using gentest: test("after_error")]] inline void after_error() {}
} // namespace quiet
]=])
  _gentest_cdr_scan(quiet CONTENT "${_content}" CODEGEN_ARGS --quiet-clang)
  _gentest_cdr_expect_failure("quiet parse error" "gentest quiet parse failure")
  _gentest_cdr_scan(loud CONTENT "${_content}")
  _gentest_cdr_expect_failure("loud parse error" "gentest quiet parse failure")

  set(_content [=[
#pragma once
namespace quiet {
[[using gentest: test("warned")]] inline void warned() {}
} // namespace quiet
]=])
  _gentest_cdr_scan(quiet_ok CONTENT "${_content}" CODEGEN_ARGS --quiet-clang)
  _gentest_cdr_expect_success("quiet clean scan")
  _gentest_cdr_expect_registered("quiet clean scan" "\"quiet/warned\"")
  if(_log MATCHES "warning:")
    message(FATAL_ERROR "--quiet-clang must still suppress warnings:\n${_log}")
  endif()
  _gentest_cdr_scan(loud_ok CONTENT "${_content}")
  _gentest_cdr_expect_success("loud clean scan")
  if(NOT _log MATCHES "unknown attribute")
    message(FATAL_ERROR "Expected the unsuppressed scan to report the unknown-attribute warning:\n${_log}")
  endif()
elseif(SCENARIO STREQUAL "shell_operator_arguments")
  # Shell operators inside one argument are ordinary text. Only a whole-token
  # operator ends a compile command (covered by CheckCodegenModuleCommandRetargeting).
  set(_content [=[
#pragma once
#if !(EXPR) || !defined(LATER_DEFINE) || !defined(EXTRA_LATER)
#error a flag after an argument containing a shell operator was dropped
#endif
namespace shell {
inline const char *greeting = GREETING;
[[using gentest: test("kept")]] inline void kept() {}
} // namespace shell
]=])
  _gentest_cdr_scan(embedded CONTENT "${_content}"
    FLAGS "-DEXPR=(1 || 0)" "-DPIPE=(1 | 2)" "-DGREETING=\"a && b | c\"" -DLATER_DEFINE=1
    CLANG_ARGS "-DEXTRA_EXPR=(0 || 1)" -DEXTRA_LATER=1)
  _gentest_cdr_expect_success("embedded shell operators")
  _gentest_cdr_expect_registered("embedded shell operators" "\"shell/kept\"")

elseif(SCENARIO STREQUAL "attribute_text_scan")
  # Attribute discovery must not depend on text that only looks like a literal
  # or a comment, nor on specifiers written between attributes and a member.
  _gentest_cdr_scan(text CONTENT [=[
#pragma once
#if 0
See the users' guide.
An "unterminated quote.
#endif
// A line comment with one " quote and an apostrophe: don't
namespace scan {
[ /* open */ [gentest
    // Scope and name belong to one active attribute.
    :: test("split_brackets")] /* close */ ] inline void split_brackets() {}
<:<:gentest::test("digraphs"), gentest::parameters(value, kTable<:0:>):>:> inline void digraphs(int value) { (void)value; }
struct <:<:gentest::fixture(suite):>:> Shared {};
#define FIRST_AND_SECOND inline void multi_first() {} inline void unannotated_second() {}
[[gentest::test("multi_first")]] FIRST_AND_SECOND
[[using gentest: test("after_skipped_text")]] inline void after_skipped_text() {}
/* see http://example.com */ [[using gentest: test("after_block_comment")]] inline void after_block_comment() {}
[[using gentest: test("comment_before_decl")]] /* https://example.com/x */ // trailing
inline void comment_before_decl() {}
[[using gentest: test("subscript"), parameters(value, kTable[kIndex[0]])]] inline void subscript(int value) { (void)value; }
struct Members {
    [[using gentest: test("inline_member")]] inline void inline_member() {}
    [[using gentest: test("plain_member")]] void plain_member() {}
    [[using gentest: test("static_member")]] static inline void static_member() {}
    [[using gentest: test("const_ref_member")]] const int &const_ref_member() { return value; }
    [[nodiscard]] [[using gentest: test("constexpr_member")]] constexpr inline int constexpr_member() const { return value; }
    void unannotated() {}
    int value = 0;
};
inline void unannotated_free() {}
} // namespace scan
]=])
  _gentest_cdr_expect_success("attribute text scan")
  _gentest_cdr_expect_registered("attribute text scan"
    "\"scan/split_brackets\"" "\"scan/digraphs(kTable<:0:>)\"" "register_shared_fixture<::scan::Shared>" "\"scan/multi_first\""
    "\"scan/after_skipped_text\"" "\"scan/after_block_comment\"" "\"scan/comment_before_decl\""
    "\"scan/subscript(kTable[kIndex[0]])\"" "\"scan/inline_member\"" "\"scan/plain_member\"" "\"scan/static_member\""
    "\"scan/const_ref_member\"" "\"scan/constexpr_member\"")
  _gentest_cdr_expect_not_registered("attribute text scan" "unannotated")
elseif(SCENARIO STREQUAL "attribute_macros")
  # Attributes are read as the compiler reads them: after macro expansion and
  # without directives. The macro definitions must not annotate anything.
  _gentest_cdr_scan(macros CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#define UNIT_TEST [[gentest::test]]
inline void after_test_macro() {}
#define FAST_TEST [[using gentest: test, tag("fast")]]
#define NAMED_TEST(name) [[using gentest: test(name)]]
#define STRINGIZED_TEST(name) [[using gentest: test("case/" #name)]] inline void name()
#define EXPORTED __attribute__((visibility("default")))
#define SUITE_FIXTURE [[gentest::fixture(suite)]]
#define SHARED_STRUCT(name) struct [[gentest::fixture(global)]] name
#define DEFINE_FUNCTION(name) inline void name() {}
#define SKIPPED [[using gentest: skip("why")]]
inline void after_skip_macro() {}
#define TAGGED test, tag("expanded")
#define LIMIT 7
#define TWICE(value) (2 * (value))
#define IF_ENABLED(...) __VA_ARGS__
namespace demo {
UNIT_TEST inline void same_line() {}
FAST_TEST
inline void previous_line() {}
NAMED_TEST("custom name") inline void named() {}
STRINGIZED_TEST(stringized) {}
UNIT_TEST EXPORTED inline void before_attribute_macro() {}
[[gentest::test]] DEFINE_FUNCTION(generated)
inline void after_generated() {}
UNIT_TEST SKIPPED inline void combined() {}
[[using gentest: TAGGED, owner("team")]] inline void inside_list() {}
[[using gentest: test, parameters(n, LIMIT, TWICE( /* half */ LIMIT ))]] inline void constant(int n) { (void)n; }
IF_ENABLED([[using gentest: test, parameters(n, LIMIT)]] inline void wrapped(int n) { (void)n; })
struct SUITE_FIXTURE ObjectLike {};
SHARED_STRUCT(FunctionLike) {};
struct Members {
    UNIT_TEST void member() {}
    [[gentest::test]]
#ifdef NEVER_DEFINED
    void inactive() {}
#else
    void behind_directives() {}
#endif
};
} // namespace demo
]=])
  _gentest_cdr_expect_success("attribute macros")
  _gentest_cdr_expect_registered("attribute macros"
    "\"demo/same_line\"" "\"demo/previous_line\"" "\"demo/custom name\"" "\"demo/case/stringized\"" "\"demo/before_attribute_macro\""
    "\"demo/generated\"" "\"demo/combined\"" "\"demo/inside_list\"" "\"expanded\""
    "\"demo/constant(LIMIT)\"" "\"demo/constant(TWICE( LIMIT ))\"" "\"demo/wrapped(LIMIT)\"" "\"demo/Members/member\"" "\"demo/Members/behind_directives\""
    "register_shared_fixture<::demo::ObjectLike>(::gentest::detail::SharedFixtureScope::Suite"
    "register_shared_fixture<::demo::FunctionLike>(::gentest::detail::SharedFixtureScope::Global")
  _gentest_cdr_expect_not_registered("attribute macros" "after_" "inactive")

  # Specifiers and every declaration of the class can carry the attribute.
  _gentest_cdr_scan(fixture_forms CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#define EXPORTED __attribute__((visibility("default")))
namespace forms {
struct [[gentest::fixture(suite)]] EXPORTED WithMacro {};
struct [[gentest::fixture(suite)]] alignas(64) Aligned {};
struct [[gentest::fixture(suite)]] Forward;
struct Forward {};
struct [[gentest::fixture(suite)]] Repeated;
struct [[gentest::fixture(suite)]] Repeated {};
struct Outer { struct Inner; };
struct [[gentest::fixture(global)]] Outer::Inner {};
struct [[gentest::fixture(suite)]] First {} first; struct Second {};
} // namespace forms
]=])
  _gentest_cdr_expect_success("fixture declaration forms")
  _gentest_cdr_expect_registered("fixture declaration forms"
    "register_shared_fixture<::forms::WithMacro>" "register_shared_fixture<::forms::Aligned>" "register_shared_fixture<::forms::Forward>"
    "register_shared_fixture<::forms::Outer::Inner>" "register_shared_fixture<::forms::First>")
  _gentest_cdr_expect_count("repeated fixture attribute" "register_shared_fixture<::forms::Repeated>" 1)
  _gentest_cdr_expect_not_registered("fixture declaration forms" "forms::Second")

  _gentest_cdr_scan(conflicting_scopes CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
struct [[gentest::fixture(suite)]] Conflicting;
struct [[gentest::fixture(global)]] Conflicting {};
]=])
  _gentest_cdr_expect_failure("conflicting fixture lifetimes" "duplicate gentest attribute 'fixture'")

  _gentest_cdr_scan(namespace_macro CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#define SUITE [[gentest::suite("renamed")]]
namespace SUITE outer {
[[gentest::test]] inline void in_suite() {}
}
]=])
  _gentest_cdr_expect_failure("removed namespace attribute in a macro" "namespace attribute 'suite' was removed")
elseif(SCENARIO STREQUAL "macro_arguments")
  # A list that a macro writes names the macros in its values, as a list in a
  # file does: the target compiler expands them, and names stay portable.
  _gentest_cdr_scan(named CODEGEN_ARGS --quiet-clang FLAGS -DFROM_COMMAND_LINE=1 CONTENT [=[
#pragma once
#include <climits>
#include <cstdint>
#define LIMIT 7
#define NESTED LIMIT
#define NEGATIVE (-1)
#define TWICE(value) (2 * (value))
#define DOUBLED TWICE
#define NEGATED -TWICE
#define FLAGS kFlag<int, 1> | kFlag<long, 4>
#define OFFSET kFlag<int, 1> + 1
#define APPLY(function, value) function(value)
#define POINT Point{1, 2}
#define WIDE long
#define TEXT "text"
#define IF_ENABLED(...) __VA_ARGS__
#define OBJECT_TEST(name) [[using gentest: test, parameters(n, LIMIT, NESTED, NEGATIVE, LIMIT + 1, -LIMIT, INT_MIN, __cplusplus, FROM_COMMAND_LINE)]] inline void name(long n)
#define CALL_TEST(name) [[using gentest: test, parameters(n, TWICE(3), TWICE( LIMIT ), TWICE(TWICE(2)), DOUBLED(4), APPLY(TWICE, 5), UINT64_C(6))]] inline void name(long n)
#define OPERATOR_TEST(name) [[using gentest: test, parameters(n, 0, NEGATED(3), FLAGS, OFFSET)]] inline void name(long n)
#define PLACE_TEST(name) [[using gentest: test, parameters(n, __LINE__, __COUNTER__)]] inline void name(long n)
#define OUTER_TEST(name) INNER_TEST(name)
#define INNER_TEST(name) [[using gentest: test, parameters(n, LIMIT)]] inline void name(long n)
#define WRAPPED_TEST(name) IF_ENABLED([[using gentest: test, parameters(n, LIMIT, __LINE__)]] inline void name(long n))
#define ROW_TEST(name) [[using gentest: test, parameters_pack((n, label), (LIMIT, TEXT), (TWICE(1), "x" TEXT))]] inline void name(long n, Label label)
#define LABEL_TEST(name) [[using gentest: test, parameters(label, TEXT, POINT)]] inline void name(Label label)
#define WORD_TEST(name) [[using gentest: test, parameters(word, LIMIT, bare)]] inline void name(const char *word)
#define TYPE_TEST(name) template <class T, int N> [[using gentest: test, template(T, WIDE), template(N, INT_MIN)]] inline void name()
#define PACK_TEST(name) template <class... Ts> [[using gentest: test, template(Ts, (int, WIDE))]] inline void name()
namespace demo {
struct Point { int x, y; };
struct Label { Label(const char *) {} Label(Point) {} };
template <class, int N> inline constexpr int kFlag = N;
OBJECT_TEST(object) {}
CALL_TEST(call) {}
OPERATOR_TEST(operators) {}
PLACE_TEST(place) {}
OUTER_TEST(outer) {}
WRAPPED_TEST(wrapped) {}
IF_ENABLED(INNER_TEST(caller) {})
ROW_TEST(row) {}
LABEL_TEST(label) {}
WORD_TEST(word) {}
TYPE_TEST(type) {}
PACK_TEST(pack) {}
struct Members { INNER_TEST(member) {} };
} // namespace demo
]=])
  _gentest_cdr_expect_success("named macro arguments")
  _gentest_cdr_expect_registered("object-like macros"
    "\"demo/object(LIMIT)\"" "\"demo/object(NESTED)\"" "\"demo/object(NEGATIVE)\"" "\"demo/object(LIMIT + 1)\"" "\"demo/object(-LIMIT)\""
    "\"demo/object(INT_MIN)\"" "\"demo/object(__cplusplus)\"" "\"demo/object(FROM_COMMAND_LINE)\"" "::demo::object(INT_MIN)")
  _gentest_cdr_expect_registered("function-like macros"
    "\"demo/call(TWICE(3))\"" "\"demo/call(TWICE( LIMIT ))\"" "\"demo/call(TWICE(TWICE(2)))\"" "\"demo/call(DOUBLED(4))\""
    "\"demo/call(APPLY(TWICE, 5))\"" "\"demo/call(UINT64_C(6))\"")
  _gentest_cdr_expect_registered("operators beside a macro name or a template"
    "\"demo/operators(0)\"" "\"demo/operators(NEGATED(3))\"" "\"demo/operators(FLAGS)\"" "\"demo/operators(OFFSET)\"")
  _gentest_cdr_expect_registered("nested definitions"
    "\"demo/place(__LINE__)\"" "\"demo/place(__COUNTER__)\"" "\"demo/outer(LIMIT)\"" "\"demo/wrapped(LIMIT)\"" "\"demo/wrapped(__LINE__)\""
    "\"demo/caller(LIMIT)\"" "\"demo/Members/member(LIMIT)\"")
  _gentest_cdr_expect_registered("typed parameters"
    "\"demo/row(LIMIT, TEXT)\"" "\"demo/label(TEXT)\"" "\"demo/label(POINT)\"" "\"demo/word(\\\"LIMIT\\\")\"" "\"demo/word(\\\"bare\\\")\""
    "\"demo/type<WIDE,INT_MIN>\"" "\"demo/pack<int,WIDE>\"")

  # Codegen needs the expansion for text that it reads itself, and for text that
  # means something else outside the macro body or after the header.
  _gentest_cdr_scan(expanded CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#define LIMIT 7
#define VALUES 1, 2
#define ROW (3, LIMIT)
#define TEXT "text"
#define SCALE(value) (3 * (value))
#define VALUE_TEST(name, value) [[using gentest: test("value/" #name), parameters(n, value, -value, SCALE(value))]] inline void name(long n)
#define LIST_TEST(name, ...) [[using gentest: test, parameters(n, __VA_ARGS__)]] inline void name(long n)
#define PASTED_TEST(name, prefix) [[using gentest: test, parameters(n, prefix##IT)]] inline void name(long n)
#define MULTIPLE_TEST(name) [[using gentest: test, parameters(n, VALUES)]] inline void name(long n)
#define ROWS_TEST(name) [[using gentest: test, parameter_rows((n, text), (TEXT, LIMIT, TEXT)), parameters_pack((a, b), ROW)]] inline void name(long n, const char *text, long a, long b)
#define PACK_TEST(name) template <class... Ts> [[using gentest: test, template(Ts, TYPES)]] inline void name()
#define TYPES (int, long)
#define RANGE_TEST(name) [[using gentest: test, range(n, 6, 1, LIMIT)]] inline void name(long n)
#define LOCAL_TEST(name) [[using gentest: test, parameters(n, LOCAL, CHANGED, REPEATED)]] inline void name(long n)
#define USED_TEST(name) [[using gentest: test, parameters(n, USES_CHANGED, JOIN(CHAN, GED), USES_REPEATED)]] inline void name(long n)
#define USES_CHANGED (CHANGED - 1)
#define USES_REPEATED (REPEATED - 1)
#define JOIN(left, right) left##right
#define LOCAL 8
#define CHANGED 9
#define REPEATED 10
namespace demo {
VALUE_TEST(negated, -1) {}
VALUE_TEST(named, LIMIT) {}
LIST_TEST(list, LIMIT, SCALE(2), VALUES, LOCAL) {}
LIST_TEST(place, __LINE__) {}
PASTED_TEST(pasted, LIM) {}
MULTIPLE_TEST(multiple) {}
ROWS_TEST(rows) {}
PACK_TEST(pack) {}
RANGE_TEST(range) {}
LOCAL_TEST(local) {}
USED_TEST(used) {}
} // namespace demo
#undef LOCAL
#undef CHANGED
#define CHANGED 90
#define REPEATED 10
#undef VALUE_TEST
]=])
  _gentest_cdr_expect_success("expanded macro arguments")
  _gentest_cdr_expect_registered("macro parameters"
    "\"demo/value/negated(-1)\"" "\"demo/value/negated(- -1)\"" "\"demo/value/negated((3 * (-1)))\""
    "\"demo/value/named(LIMIT)\"" "\"demo/value/named(-LIMIT)\"" "\"demo/value/named((3 * (LIMIT)))\"" "\"demo/pasted(LIMIT)\"")
  _gentest_cdr_expect_registered("several arguments"
    "\"demo/list(1)\"" "\"demo/list(2)\"" "\"demo/list(8)\"" "\"demo/place(27)\"" "\"demo/multiple(1)\"" "\"demo/multiple(2)\""
    "\"demo/rows[text](3, 7)\"" "\"demo/pack<int,long>\"" "\"demo/range(7)\"")
  _gentest_cdr_expect_registered("later definitions" "\"demo/local(8)\"" "\"demo/local(9)\"" "\"demo/local(REPEATED)\""
    "\"demo/used((9 - 1))\"" "\"demo/used(9)\"" "\"demo/used(USES_REPEATED)\"")

  # The macros of a header can differ between the sources that include it.
  set(_work "${_root}/contexts")
  gentest_fixture_write_file("${_work}/cases.hpp" [=[
#pragma once
#define MODE_TEST(name, ...) [[using gentest: test, parameters(n, MODE, __VA_ARGS__)]] inline void name(long n)
namespace demo {
MODE_TEST(mode, MODE + 1) {}
} // namespace demo
]=])
  gentest_fixture_write_file("${_work}/one.cpp" "#define MODE 1\n#include \"cases.hpp\"\n#undef MODE\n")
  gentest_fixture_write_file("${_work}/two.cpp" "#define MODE 2\n#include \"cases.hpp\"\n")
  set(_entries)
  foreach(_source IN ITEMS one two)
    gentest_fixture_make_compdb_entry(_entry
      DIRECTORY "${_work}" FILE "${_work}/${_source}.cpp" ARGUMENTS "${_clangxx}" -std=c++20 -c "${_work}/${_source}.cpp")
    list(APPEND _entries "${_entry}")
  endforeach()
  gentest_fixture_write_compdb("${_work}/compile_commands.json" ${_entries})
  file(MAKE_DIRECTORY "${_work}/generated")
  execute_process(
    COMMAND "${PROG}" --quiet-clang --compdb "${_work}" --host-clang "${_clangxx}"
      --tu-out-dir "${_work}/generated" --artifact-manifest "${_work}/generated/manifest.json"
      --header-registration-output "${_work}/generated/one.cpp" --scan-slot-kind authored-tu
      --header-registration-output "${_work}/generated/two.cpp" --scan-slot-kind authored-tu
      "${_work}/one.cpp" "${_work}/two.cpp"
    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
  set(_log "${_out}\n${_err}")
  _gentest_cdr_expect_success("macro with two definitions")
  file(READ "${_work}/generated/one.cpp" _registration)
  _gentest_cdr_expect_registered("macro with two definitions" "\"demo/mode(MODE)\"" "\"demo/mode(MODE + 1)\"")

  # Generated code imports a named module, which does not export its macros.
  gentest_find_clang_scan_deps(_scan_deps "${_clangxx}")
  set(_work "${_root}/module")
  set(_module "${_work}/cases.cppm")
  gentest_fixture_write_file("${_module}" [=[
export module macro.cases;
#define LIMIT 7
#define LIMIT_TEST(name, ...) [[using gentest: test, parameters(n, LIMIT, FROM_COMMAND_LINE, __VA_ARGS__)]] inline void name(long n)
export namespace demo {
LIMIT_TEST(imported, LIMIT + 1, FROM_COMMAND_LINE + 1) {}
} // namespace demo
]=])
  gentest_fixture_make_compdb_entry(_entry
    DIRECTORY "${_work}" FILE "${_module}" ARGUMENTS "${_clangxx}" -std=c++20 -DFROM_COMMAND_LINE=3 -c "${_module}")
  gentest_fixture_write_compdb("${_work}/compile_commands.json" "${_entry}")
  file(MAKE_DIRECTORY "${_work}/generated")
  execute_process(
    COMMAND "${PROG}" --quiet-clang --compdb "${_work}" --host-clang "${_clangxx}" --clang-scan-deps "${_scan_deps}"
      --tu-out-dir "${_work}/generated" --artifact-manifest "${_work}/generated/manifest.json" --compile-context-id module
      --module-registration-output "${_work}/generated/registration.cpp" "${_module}"
    RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
  set(_log "${_out}\n${_err}")
  _gentest_cdr_expect_success("macros in a module")
  file(GLOB _generated "${_work}/generated/*.h" "${_work}/generated/*.cpp")
  set(_registration "")
  foreach(_file IN LISTS _generated)
    file(READ "${_file}" _content)
    string(APPEND _registration "${_content}")
  endforeach()
  _gentest_cdr_expect_registered("macros in a module"
    "\"demo/imported(7)\"" "\"demo/imported(7 + 1)\"" "\"demo/imported(FROM_COMMAND_LINE)\"" "\"demo/imported(FROM_COMMAND_LINE + 1)\"")
elseif(SCENARIO STREQUAL "listed_system_header")
  # A listed header keeps its cases when an include directory or the file that
  # includes it, such as a precompiled header, makes it a system header. Other
  # system headers stay ignored.
  foreach(_reason IN ITEMS pragma directory)
    set(_work "${_root}/${_reason}")
    gentest_fixture_write_file("${_work}/vendor/vendor.hpp" "#pragma once\n[[gentest::test]] inline void vendored() {}\n")
    gentest_fixture_write_file("${_work}/system/cases.hpp" [=[
#pragma once
#include <vendor.hpp>
namespace sys {
struct [[gentest::fixture(suite)]] Shared {};
[[gentest::test]] inline void listed(Shared &) {}
} // namespace sys
]=])
    gentest_fixture_write_file("${_work}/wrapper.hpp" "#pragma GCC system_header\n#include \"system/cases.hpp\"\n")
    gentest_fixture_write_file("${_work}/main.cpp" "#include <vendor.hpp>\nvoid unrelated() {}\n")

    set(_flags -std=c++20 -isystem "${_work}/vendor")
    if(_reason STREQUAL "pragma")
      list(APPEND _flags -include "${_work}/wrapper.hpp")
    else()
      list(APPEND _flags -isystem "${_work}/system" -include cases.hpp)
    endif()
    gentest_fixture_make_compdb_entry(_entry
      DIRECTORY "${_work}" FILE "${_work}/main.cpp" ARGUMENTS "${_clangxx}" ${_flags} -c "${_work}/main.cpp")
    gentest_fixture_write_compdb("${_work}/compile_commands.json" "${_entry}")

    file(MAKE_DIRECTORY "${_work}/generated")
    execute_process(
      COMMAND "${PROG}" --quiet-clang --compdb "${_work}" --host-clang "${_clangxx}"
        --tu-out-dir "${_work}/generated" --artifact-manifest "${_work}/generated/manifest.json"
        --header-registration-output "${_work}/generated/main.cpp" --scan-slot-kind authored-tu
        --header-registration-output "${_work}/generated/header.cpp" --scan-slot-kind fallback-header
        "${_work}/main.cpp" "${_work}/system/cases.hpp"
      RESULT_VARIABLE _rc OUTPUT_VARIABLE _out ERROR_VARIABLE _err)
    set(_log "${_out}\n${_err}")
    _gentest_cdr_expect_success("system header by ${_reason}")
    file(READ "${_work}/generated/main.cpp" _registration)
    _gentest_cdr_expect_registered("system header by ${_reason}" "\"sys/listed\"" "register_shared_fixture<::sys::Shared>")
    _gentest_cdr_expect_not_registered("system header by ${_reason}" "vendored")
  endforeach()
elseif(SCENARIO STREQUAL "global_fixture_type")
  # A fixture type in the global namespace keeps its canonical spelling and is
  # never bound to a same-named type declared elsewhere.
  _gentest_cdr_scan(global CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
struct GFx {};
namespace other {
struct [[using gentest: fixture(suite)]] GFx {};
} // namespace other
namespace ns {
struct LFx {};
[[using gentest: test("global_local")]] inline void global_local(GFx &fx) { (void)fx; }
[[using gentest: test("ns_local")]] inline void ns_local(LFx &fx) { (void)fx; }
namespace inner {
struct GFx {};
[[using gentest: test("inner_global")]] inline void inner_global(::GFx &fx) { (void)fx; }
[[using gentest: test("inner_own")]] inline void inner_own(GFx &fx) { (void)fx; }
} // namespace inner
} // namespace ns
namespace other::deep {
[[using gentest: test("other_global")]] inline void other_global(::GFx &fx) { (void)fx; }
[[using gentest: test("other_shared")]] inline void other_shared(other::GFx &fx) { (void)fx; }
} // namespace other::deep
]=])
  _gentest_cdr_expect_success("global fixture type")
  _gentest_cdr_expect_not_registered("global fixture type" "FixtureHandle<ns::GFx>" "FixtureHandle<other::deep::GFx>")
  _gentest_cdr_expect_count("global fixture type" "auto fx0_ = ::gentest::detail::FixtureHandle<GFx>::empty()" 3)
  _gentest_cdr_expect_count("global fixture type" "auto fx0_ = ::gentest::detail::FixtureHandle<ns::LFx>::empty()" 1)
  _gentest_cdr_expect_count("global fixture type" "auto fx0_ = ::gentest::detail::FixtureHandle<ns::inner::GFx>::empty()" 1)
  _gentest_cdr_expect_registered("global fixture type" "\"other::GFx\")) return")
elseif(SCENARIO STREQUAL "numeric_axes")
  # Axis generators classify the parameter by its real type and parse whole
  # literals; anything else is an error instead of a silent 0.
  _gentest_cdr_scan(values CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <cstddef>
namespace axis {
using Wide = long double;
[[using gentest: test("ld"), range(x, 0.0, 0.25, 1.0)]] inline void ld(Wide x) { (void)x; }
[[using gentest: test("hex"), range(i, 0x10, 1, 0x12)]] inline void hex(int i) { (void)i; }
[[using gentest: test("lin"), linspace(x, 0, 1, 1e3)]] inline void lin(double x) { (void)x; }
[[using gentest: test("big"), range(i, 9223372036854775805, 1, 9223372036854775807)]] inline void big(long long i) { (void)i; }
[[using gentest: test("sep"), range(n, 1'000u, 500, 2'000UL)]] inline void sep(const std::size_t &n) { (void)n; }
[[using gentest: test("down"), range(i, 1, -1, -1)]] inline void down(short i) { (void)i; }
[[using gentest: test("flt"), range(f, 2.5e-1f, .25, 7.5e-1)]] inline void flt(float f) { (void)f; }
[[using gentest: test("geo"), geom(i, 0b1, 2, 4)]] inline void geo(unsigned i) { (void)i; }
} // namespace axis
]=])
  _gentest_cdr_expect_success("numeric axes")
  _gentest_cdr_expect_registered("numeric axes"
    "\"axis/ld(0)\"" "\"axis/ld(0.25)\"" "\"axis/ld(0.5)\"" "\"axis/ld(0.75)\"" "\"axis/ld(1)\""
    "\"axis/hex(16)\"" "\"axis/hex(17)\"" "\"axis/hex(18)\""
    "\"axis/lin(0)\"" "\"axis/lin(1)\""
    "\"axis/big(9223372036854775805)\"" "\"axis/big(9223372036854775806)\"" "\"axis/big(9223372036854775807)\""
    "\"axis/sep(1000)\"" "\"axis/sep(1500)\"" "\"axis/sep(2000)\""
    "\"axis/down(1)\"" "\"axis/down(0)\"" "\"axis/down(-1)\""
    "\"axis/flt(0.25)\"" "\"axis/flt(0.5)\"" "\"axis/flt(0.75)\""
    "\"axis/geo(1)\"" "\"axis/geo(2)\"" "\"axis/geo(4)\"" "\"axis/geo(8)\"")
  _gentest_cdr_expect_count("numeric axes" "\"axis/ld(" 5)
  _gentest_cdr_expect_count("numeric axes" "\"axis/hex(" 3)
  _gentest_cdr_expect_count("numeric axes" "\"axis/lin(" 1000)
  _gentest_cdr_expect_count("numeric axes" "\"axis/big(" 3)

  # Floating-point sequences end at the bound that was written.
  _gentest_cdr_scan(floating_ends CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace axis {
[[using gentest: test("lin"), linspace(x, 0.0, 0.7, 36)]] inline void lin(double x) { (void)x; }
[[using gentest: test("lin_wide"), linspace(x, -1.7e308, 1.7e308, 3)]] inline void lin_wide(double x) { (void)x; }
[[using gentest: test("far"), range(x, 100, 0.01, 128.17)]] inline void far(double x) { (void)x; }
[[using gentest: test("near"), range(x, 0, 0.1, 0.3)]] inline void near(double x) { (void)x; }
[[using gentest: test("down"), range(x, 0.3, -0.1, -0.3)]] inline void down(double x) { (void)x; }
[[using gentest: test("short"), range(x, 0, 0.1, 0.35)]] inline void between(double x) { (void)x; }
[[using gentest: test("tiny"), range(x, 1e-9, 1e-10, 1.3e-9)]] inline void tiny(double x) { (void)x; }
[[using gentest: test("log"), logspace(x, 0, 3, 48)]] inline void log(double x) { (void)x; }
} // namespace axis
]=])
  _gentest_cdr_expect_success("floating-point ends")
  _gentest_cdr_expect_registered("floating-point ends"
    "\"axis/lin(0.69999999999999996)\"" "\"axis/lin(0.02)\""
    "\"axis/lin_wide(-1.6999999999999999e+308)\"" "\"axis/lin_wide(0)\"" "\"axis/lin_wide(1.6999999999999999e+308)\""
    "\"axis/far(128.16999999999999)\"" "\"axis/near(0.20000000000000001)\"" "\"axis/near(0.29999999999999999)\""
    "\"axis/down(-0.29999999999999999)\"" "\"axis/short(0.30000000000000004)\""
    "\"axis/tiny(1.3000000000000001e-09)\"" "\"axis/log(1000)\"")
  _gentest_cdr_expect_count("floating-point ends" "\"axis/lin(" 36)
  _gentest_cdr_expect_count("floating-point ends" "\"axis/far(" 2818)
  _gentest_cdr_expect_count("floating-point ends" "\"axis/near(" 4)
  _gentest_cdr_expect_count("floating-point ends" "\"axis/down(" 7)
  _gentest_cdr_expect_count("floating-point ends" "\"axis/short(" 4)
  _gentest_cdr_expect_count("floating-point ends" "\"axis/tiny(" 4)

  # Integer sequences are exact over the whole range of long long.
  _gentest_cdr_scan(integer_precision CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace axis {
[[using gentest: test("start"), geom(n, 9007199254740993, 1, 1)]] inline void start(long long n) { (void)n; }
[[using gentest: test("rounded"), geom(n, 9007199254740993, 0.5, 2)]] inline void rounded(long long n) { (void)n; }
[[using gentest: test("geom"), geom(n, 1, 3, 40)]] inline void geom(long long n) { (void)n; }
[[using gentest: test("negative"), geom(n, 1, -2, 64)]] inline void negative(long long n) { (void)n; }
[[using gentest: test("min"), geom(n, -4611686018427387904, 2, 2)]] inline void min(long long n) { (void)n; }
[[using gentest: test("log"), logspace(n, 0, 39, 40, 3)]] inline void log(long long n) { (void)n; }
[[using gentest: test("half"), logspace(n, 0, 3, 7, 4)]] inline void half(long long n) { (void)n; }
} // namespace axis
]=])
  _gentest_cdr_expect_success("integer precision")
  _gentest_cdr_expect_registered("integer precision"
    "\"axis/start(9007199254740993)\"" "\"axis/rounded(9007199254740993)\""
    "\"axis/geom(16677181699666569)\"" "\"axis/geom(50031545098999707)\"" "\"axis/geom(4052555153018976267)\""
    "\"axis/negative(4611686018427387904)\"" "\"axis/negative(-9223372036854775808)\"" "\"axis/min(-9223372036854775808)\""
    "\"axis/log(1)\"" "\"axis/log(50031545098999707)\"" "\"axis/log(4052555153018976267)\""
    "\"axis/half(1)\"" "\"axis/half(2)\"" "\"axis/half(32)\"" "\"axis/half(64)\"")

  foreach(_axis IN ITEMS "geom(n, 1, 3, 41)" "geom(n, 3037000500, 3037000500, 2)" "logspace(n, 0, 40, 41, 3)")
    _gentest_cdr_scan(integer_overflow CODEGEN_ARGS --quiet-clang
      CONTENT "#pragma once\n[[using gentest: test, ${_axis}]] inline void overflow(long long n) { (void)n; }\n")
    _gentest_cdr_expect_failure("${_axis}" "produced a value outside the representable range")
  endforeach()

  # Only the call converts to a narrower type; the case name shows the value.
  _gentest_cdr_scan(narrow CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace axis {
using Real = float;
[[using gentest: test("narrow"), linspace(x, 0.0, 1.0, 11)]] inline void narrow(const Real &x) { (void)x; }
} // namespace axis
]=])
  _gentest_cdr_expect_success("narrow axis")
  _gentest_cdr_expect_registered("narrow axis"
    "\"axis/narrow(0.10000000000000001)\"" "::axis::narrow(static_cast<float>(0.10000000000000001))")

  _gentest_cdr_scan(named_constant CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace axis {
inline constexpr int kLast = 3;
[[using gentest: test("named"), range(i, 0, 1, kLast)]] inline void named(int i) { (void)i; }
} // namespace axis
]=])
  _gentest_cdr_expect_failure("named axis bound" "end 'kLast' is not an integer literal")

  _gentest_cdr_scan(partial_literal CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace axis {
[[using gentest: test("partial"), linspace(x, 0, 1.5.2, 3)]] inline void partial(double x) { (void)x; }
} // namespace axis
]=])
  _gentest_cdr_expect_failure("partially numeric axis bound" "end '1.5.2' is not a finite numeric literal")

  _gentest_cdr_scan(substring_type CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace axis {
struct Point {};
[[using gentest: test("substring"), range(p, 0, 1, 2)]] inline void substring(Point p) { (void)p; }
} // namespace axis
]=])
  _gentest_cdr_expect_failure("non-numeric axis parameter" "Point' (parameter 'p'); expected an integer or floating-point type")
elseif(SCENARIO STREQUAL "string_literal_parameters")
  # String-literal parameter values reach the generated call verbatim.
  _gentest_cdr_scan(escapes CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <string_view>
#include <utility>
namespace esc {
[[using gentest: test("str"), parameters(s, "a\x41", "nul\0x", "q\"uote\\")]] inline void str(std::string_view s) { (void)s; }
[[using gentest: test("wide"), parameters(s, "w\x41")]] inline void wide(std::wstring_view s) { (void)s; }
[[using gentest: test("chr"), parameters(c, "\n", "a")]] inline void chr(char c) { (void)c; }
[[using gentest: test("expr"), parameters(p, "std::pair<int, int>{1, 2}")]] inline void expr(std::pair<int, int> p) { (void)p; }
[[using gentest: test("name\x41\ttab")]] inline void named() {}
} // namespace esc
]=])
  _gentest_cdr_expect_success("string literal parameters")
  _gentest_cdr_expect_registered("string literal parameters"
    [=[esc::str("a\x41")]=] [=[esc::str("nul\0x")]=] [=[esc::str("q\"uote\\")]=]
    [=[esc::wide(L"w\x41")]=] [=[esc::chr('\n')]=] [=[esc::chr('a')]=]
    [=[esc::expr(std::pair<int, int>{1, 2})]=] [=["esc/nameA\ttab"]=])
  _gentest_cdr_expect_not_registered("string literal parameters" [=["ax41"]=] [=["nul0x"]=])

  # Names, labels and values accept the literal forms C++ does.
  _gentest_cdr_scan(joined CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <cstddef>
#include <string_view>
namespace lit {
[[using gentest: test("a long "
                      "name"), skip(R"(needs "hardware")"), owner("team " "a"), req("REQ-" "1")]] inline void joined() {}
[[using gentest: test("wide"), parameters(s, R"(raw\n)", "one " "two")]] inline void wide(std::wstring_view s) { (void)s; }
template <std::size_t N> struct Fixed {
    char text[N]{};
    consteval Fixed(const char (&source)[N]) { for (std::size_t i = 0; i < N; ++i) text[i] = source[i]; }
};
template <Fixed Text, int Number>
[[using gentest: test("fixed"), template(Text, "abc", Fixed("def")), template(Number, "3")]] void fixed() {}
struct Short : Fixed<4> { using Fixed<4>::Fixed; };
template <Fixed... Texts> [[using gentest: test("texts"), template(Texts, ("abc", "de"))]] void texts() {}
template <Short... Texts> [[using gentest: test("inherited"), template(Texts, ("abc", "def"))]] void inherited() {}
template <class... Types> [[using gentest: test("types"), template(Types, (int, "Fixed<4>"))]] void types() {}
template <int... Numbers> [[using gentest: test("numbers"), template(Numbers, ("1 + 1", 3))]] void numbers() {}
} // namespace lit
]=])
  _gentest_cdr_expect_success("joined literals")
  _gentest_cdr_expect_registered("joined literals"
    [=["lit/a long name"]=] [=["needs \"hardware\""]=] [=["team a"]=] [=["REQ-1"]=]
    [=[lit::wide(LR"(raw\n)")]=] [=[lit::wide(L"one " "two")]=] [=[lit::fixed<"abc", 3>()]=] [=[lit::fixed<Fixed("def"), 3>()]=]
    [=[lit::texts<"abc", "de">()]=] [=[lit::inherited<"abc", "def">()]=] [=[lit::types<int, Fixed<4>>()]=] [=[lit::numbers<1 + 1, 3>()]=])

  _gentest_cdr_scan(not_a_literal CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#define PREFIX "a/"
[[using gentest: test(PREFIX "name")]] inline void named() {}
]=])
  _gentest_cdr_expect_failure("macro in a test name" "'test' cannot evaluate PREFIX \"name\"")
elseif(SCENARIO STREQUAL "template_fixture_bindings")
  # A fixture parameter typed by a bound template parameter is instantiated
  # with the bound type; unbound template parameters are diagnosed.
  _gentest_cdr_scan(bound CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace tpl {
struct FxA {};
struct [[using gentest: fixture(suite)]] FxB {};
namespace nested {
struct FxC {};
} // namespace nested
using Alias = nested::FxC;
template <typename T> [[using gentest: test("tfx"), template(T, FxA, tpl::FxB, Alias)]] void tfx(T &fx) { (void)fx; }
template <typename T> [[using gentest: test("deduced"), parameters(value, 1)]] void deduced(T value) { (void)value; }
template <typename T = int> [[using gentest: test("defaulted")]] void defaulted() {}
} // namespace tpl
]=])
  _gentest_cdr_expect_success("template fixture bindings")
  _gentest_cdr_expect_registered("template fixture bindings"
    "auto fx0_ = ::gentest::detail::FixtureHandle<tpl::FxA>::empty()"
    "auto fx0_ = ::gentest::detail::FixtureHandle<tpl::nested::FxC>::empty()"
    "::gentest::detail::SharedFixtureScope::Suite, \"tpl\", \"tpl::FxB\""
    "\"tpl/tfx<FxA>\"" "\"tpl/tfx<tpl::FxB>\"" "\"tpl/tfx<Alias>\"" "tpl::deduced<>(1)" "tpl::defaulted<>()")
  _gentest_cdr_expect_not_registered("template fixture bindings" "type-parameter")

  _gentest_cdr_scan(unbound CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace tpl {
template <typename T> [[using gentest: test("unbound")]] void unbound();
} // namespace tpl
]=])
  _gentest_cdr_expect_failure("unbound template parameter" "function template requires a 'template(T, ...)' attribute")

  _gentest_cdr_scan(dependent CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace tpl {
template <typename T> struct Box {};
template <typename T> [[using gentest: test("dependent"), template(T, int)]] void dependent(Box<T> &fx) { (void)fx; }
} // namespace tpl
]=])
  _gentest_cdr_expect_failure("dependent fixture parameter" "which depends on a template parameter")

  _gentest_cdr_scan(unresolved CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace tpl {
template <typename T> struct Box {};
template <typename T> [[using gentest: test("unresolved"), template(T, Box<int>)]] void unresolved(T &fx) { (void)fx; }
} // namespace tpl
]=])
  _gentest_cdr_expect_failure("unresolvable fixture binding" "cannot use template binding 'Box<int>' as the fixture type")
elseif(SCENARIO STREQUAL "unnameable_fixture_types")
  # The generated source repeats the fixture type, so the type needs a name.
  set(_types [=[
namespace fix {
namespace { struct Hidden {}; }
template <typename T> struct Box { T value; };
inline struct {} unnamed;
inline auto lambda = [] {};
using HiddenAlias = Hidden;
struct Named {};
using NamedStruct = struct {};
} // namespace fix
]=])
  _gentest_cdr_scan(named CODEGEN_ARGS --quiet-clang CONTENT "#pragma once
${_types}
namespace fix {
[[gentest::test]] inline void named(Named &, Box<Named> &, NamedStruct &) {}
} // namespace fix
")
  _gentest_cdr_expect_success("named fixtures")
  _gentest_cdr_expect_registered("named fixtures" "\"fix/named\"" "FixtureHandle<fix::Box<fix::Named>>" "FixtureHandle<fix::NamedStruct>")

  set(_index 0)
  foreach(_parameter IN ITEMS
      "Hidden &fixture" "HiddenAlias *fixture" "Box<Hidden> &fixture" "decltype(unnamed) &fixture" "decltype(lambda) &fixture")
    _gentest_cdr_scan(unnameable_${_index} CODEGEN_ARGS --quiet-clang CONTENT "#pragma once
${_types}
namespace fix {
[[gentest::test]] inline void unnameable(${_parameter}) {}
} // namespace fix
")
    _gentest_cdr_expect_failure("${_parameter}" "cases.hpp:13: fixture parameter 'fixture' has type")
    _gentest_cdr_expect_failure("${_parameter}" "generated code cannot name; use a named type outside anonymous namespaces")
    math(EXPR _index "${_index} + 1")
  endforeach()

  _gentest_cdr_scan(unnameable_binding CODEGEN_ARGS --quiet-clang CONTENT "#pragma once
${_types}
namespace fix {
template <typename T> [[using gentest: test, template(T, HiddenAlias)]] inline void unnameable(T &) {}
} // namespace fix
")
  _gentest_cdr_expect_failure("template binding" "fixture parameter '<unnamed>' has type 'fix::(anonymous namespace)::Hidden'")

  # The registration of a shared fixture needs one concrete type.
  set(_index 0)
  foreach(_fixture IN ITEMS
      "template <typename T> struct [[gentest::fixture(suite)]] Table {};"
      "template <typename T> struct Table; template <> struct [[gentest::fixture(suite)]] Table<int> {};"
      "template <typename T> struct Table; template <typename T> struct [[gentest::fixture(suite)]] Table<T *> {};"
      "template <typename T> struct Outer { struct [[gentest::fixture(suite)]] Table {}; };"
      "template <typename T> struct Outer; template <> struct Outer<int> { struct [[gentest::fixture(suite)]] Table {}; };")
    _gentest_cdr_scan(shared_template_${_index} CODEGEN_ARGS --quiet-clang
      CONTENT "#pragma once\nnamespace fix {\n${_fixture}\n} // namespace fix\n")
    _gentest_cdr_expect_failure("${_fixture}"
      "cases.hpp:3: 'fixture(suite)' cannot be used in a class template; derive a named struct from the specialization you need")
    math(EXPR _index "${_index} + 1")
  endforeach()

  _gentest_cdr_scan(shared_anonymous CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace fix {
namespace {
struct [[gentest::fixture(global)]] Hidden {};
} // namespace
} // namespace fix
]=])
  _gentest_cdr_expect_failure("anonymous shared fixture"
    "cases.hpp:4: 'fixture(global)' cannot be used in an anonymous namespace; move the fixture to a named namespace")

  _gentest_cdr_scan(derived CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace fix {
template <typename T> struct Table { T rows{}; };
struct [[gentest::fixture(suite)]] IntTable : Table<int> {};
[[gentest::test]] inline void derived(IntTable &table, Table<char> &local) { (void)table; (void)local; }
} // namespace fix
]=])
  _gentest_cdr_expect_success("derived shared fixture")
  _gentest_cdr_expect_registered("derived shared fixture"
    "register_shared_fixture<::fix::IntTable>" "FixtureHandle<fix::Table<char>>")
elseif(SCENARIO STREQUAL "display_name_uniqueness")
  # Source coordinates for the diagnostic can coincide for distinct declarations.
  _gentest_cdr_scan(same_line CODEGEN_ARGS --quiet-clang CONTENT [=[
struct Fixture {};
[[gentest::test]] void f(); [[gentest::test]] void f(Fixture &);
]=])
  _gentest_cdr_expect_failure("same-line overloads" "duplicate test name 'f'")

  _gentest_cdr_scan(same_line_display CODEGEN_ARGS --quiet-clang CONTENT [=[
[[using gentest: test("p"), parameters(i, 1, 2)]] void p(int i); [[gentest::test("p(1)")]] void q();
]=])
  _gentest_cdr_expect_failure("same-line display name" "duplicate test name 'p(1)'")

  # Registered names must be unique even when the base names differ.
  _gentest_cdr_scan(collision CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace dup {
[[using gentest: test("p"), parameters(i, 1, 2)]] inline void with_axis(int i) { (void)i; }
[[using gentest: test("p(1)")]] inline void spelled_out() {}
} // namespace dup
]=])
  _gentest_cdr_expect_failure("display name collision" "duplicate test name 'dup/p(1)'")

  _gentest_cdr_scan(named_row_collision CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace dup {
[[using gentest: test("p"), parameters_pack((i), ("row", 1))]] inline void with_row(int i) { (void)i; }
[[using gentest: test("p[row]")]] inline void spelled_out() {}
} // namespace dup
]=])
  _gentest_cdr_expect_failure("named row display name collision" "duplicate test name 'dup/p[row]'")

  _gentest_cdr_scan(distinct CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace dup {
[[using gentest: test("p"), parameters(i, 1, 2)]] inline void with_axis(int i) { (void)i; }
[[using gentest: test("p(3)")]] inline void spelled_out() {}
} // namespace dup
]=])
  _gentest_cdr_expect_success("distinct display names")
  _gentest_cdr_expect_registered("distinct display names" "\"dup/p(1)\"" "\"dup/p(2)\"" "\"dup/p(3)\"")
elseif(SCENARIO STREQUAL "member_template_arguments")
  # Template arguments containing "::" are not part of the member name.
  _gentest_cdr_scan(member CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <string>
#include <utility>
namespace memtpl {
struct Fixture {
    template <typename T>
    [[using gentest: test("typed"), template(T, std::string, std::pair<std::string, int>)]]
    void typed() {}
    [[using gentest: test("less"), parameters(rhs, 7)]]
    bool operator<(int rhs) { return rhs == 7; }
};
} // namespace memtpl
]=])
  _gentest_cdr_expect_success("member template arguments")
  _gentest_cdr_expect_registered("member template arguments"
    ".template typed<std::string>()" ".template typed<std::pair<std::string, int>>()" ".operator<(7)")
  _gentest_cdr_expect_not_registered("member template arguments" ".template string>" ".template pair<")
elseif(SCENARIO STREQUAL "argument_splitting")
  # Commas inside template argument lists do not separate attribute arguments.
  _gentest_cdr_scan(templates CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <array>
#include <functional>
#include <map>
#include <utility>
#include <vector>
namespace split {
template <class T> using Vec3 = std::array<T, 3>;
template <class T>
[[using gentest: test("types"), template(T, std::map<int, std::vector<std::vector<int>>, std::less<>>, std::pair<Vec3<float>, int>)]]
void types() { (void)T{}; }
template <class... Ts>
[[using gentest: test("pack"), template(Ts, (std::less<>, std::map<int, std::vector<std::vector<int>>>, char))]]
void pack() { static_assert(sizeof...(Ts) == 3); }
[[using gentest: test("rows"), parameters_pack((v, n), (std::pair<Vec3<int>, std::vector<std::vector<int>>>{}, 2))]]
inline void rows(std::pair<Vec3<int>, std::vector<std::vector<int>>> v, int n) { (void)v; (void)n; }
[[using gentest: test("compare"), parameters_pack((less, greater), (1 < 2, 4 > (3)))]]
inline void compare(bool less, bool greater) { (void)less; (void)greater; }
} // namespace split
]=])
  _gentest_cdr_expect_success("argument splitting")
  _gentest_cdr_expect_registered("argument splitting"
    "split::types<std::map<int, std::vector<std::vector<int>>, std::less<>>>()" "split::types<std::pair<Vec3<float>, int>>()"
    "split::pack<std::less<>, std::map<int, std::vector<std::vector<int>>>, char>()"
    "split::rows(std::pair<Vec3<int>, std::vector<std::vector<int>>>{}, 2)" "split::compare(1 < 2, 4 > (3))")
elseif(SCENARIO STREQUAL "death_parameter_transfer")
  _gentest_cdr_scan(access CONTENT [=[
#pragma once
struct WithPrivateDefault {
private:
    static int load();
public:
    [[using gentest: test, death]] void test_input(int = load()) {}
};
]=])
  _gentest_cdr_expect_failure("private death-test default" "default argument names inaccessible member 'WithPrivateDefault::load'")
  # Replaying an operator expression would reopen overload resolution.
  _gentest_cdr_scan(operator_default CONTENT [=[
#pragma once
struct Value {};
int operator+(Value, int);
[[using gentest: test, death]] inline void overloaded_operator(int = Value{} + 1) {}
]=])
  _gentest_cdr_expect_failure("overloaded operator in default" "cannot preserve declaration-site binding for death-test default argument (CXXOperatorCallExpr)")

  # Completing Late makes the Base* constructor viable after the declaration.
  _gentest_cdr_scan(ctor_binding CONTENT [=[
#pragma once
struct Base {};
struct Late;
struct Input { Input(void *); Input(Base *); };
[[using gentest: test, death]] inline void chosen(const Input & = Input{static_cast<Late *>(nullptr)}) {}
struct Late : Base {};
]=])
  _gentest_cdr_expect_failure("constructor default lookup" "cannot preserve overloaded construction or conversion")

  _gentest_cdr_scan(dependent_binding CONTENT [=[
#pragma once
long width(long);
template <class T = int>
[[using gentest: test, death]] inline void chosen(decltype(width(T{})) = 4294967303LL) {}
int width(int);
]=])
  _gentest_cdr_expect_failure("dependent declaration lookup" "cannot preserve a dependent parameter type in a death test")

  _gentest_cdr_scan(transfer CONTENT [=[
#pragma once
struct Input {
    Input();
    Input(Input &&);
    ~Input();
};
[[using gentest: test, death]] inline void test_input(Input = {}) {}
]=])
  _gentest_cdr_expect_success("death-test value parameter scan")
  execute_process(
    COMMAND "${_clangxx}" -std=c++20 -Wno-unknown-attributes "-I${GENTEST_SOURCE_DIR}/include"
      -fsyntax-only "${_root}/transfer/generated/registration.cpp"
    RESULT_VARIABLE _compile_rc OUTPUT_VARIABLE _compile_out ERROR_VARIABLE _compile_err)
  if(_compile_rc EQUAL 0 OR NOT _compile_err MATCHES "must be passed by reference")
    message(FATAL_ERROR "Expected an unsafe by-value death parameter diagnostic.\n${_compile_out}${_compile_err}")
  endif()

elseif(SCENARIO STREQUAL "discarded_results")
  # A discarded result is never bound to a local: that would copy a reference
  # return (and "_" would be a reserved name at global scope).
  _gentest_cdr_scan(returns CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <vector>
namespace ret {
struct NonCopyable {
    NonCopyable(const NonCopyable &) = delete;
};
[[using gentest: test("noncopyable")]] NonCopyable &noncopyable();
[[using gentest: test("by_value")]] int by_value();
[[using gentest: bench("table")]] const std::vector<int> &table();
[[using gentest: bench("nothing")]] void nothing();
} // namespace ret
]=])
  _gentest_cdr_expect_success("discarded results")
  _gentest_cdr_expect_registered("discarded results"
    "static_cast<void>(::ret::noncopyable())" "static_cast<void>(::ret::by_value())"
    "\"ret/table\"" "\"ret/nothing\"")
  _gentest_cdr_expect_not_registered("discarded results" "const auto _" "auto _ =")
elseif(SCENARIO STREQUAL "additive_include_boundary")
  # The include for a declaring header is derived from the compile-context
  # source directory only on a path-component boundary.
  set(_content [=[
#pragma once
namespace inc {
[[using gentest: test("included")]] inline void included() {}
} // namespace inc
]=])
  _gentest_cdr_scan(partial_component HEADER "mysrc/cases.hpp" CONTENT "${_content}"
    CODEGEN_ARGS --quiet-clang --compile-context-id "demo_target:src/cases.hpp")
  _gentest_cdr_expect_success("partial path component")
  _gentest_cdr_expect_registered("partial path component" "\"inc/included\"" "mysrc/cases.hpp\"")
  _gentest_cdr_expect_not_registered("partial path component" "#include \"src/cases.hpp\"")

  _gentest_cdr_scan(whole_component HEADER "pkg/src/cases.hpp" CONTENT "${_content}"
    CODEGEN_ARGS --quiet-clang --compile-context-id "demo_target:src/cases.hpp")
  _gentest_cdr_expect_success("whole path component")
  _gentest_cdr_expect_registered("whole path component" "#include \"src/cases.hpp\"")

  # Another directory with the name of the source's directory holds a different
  # header, whether or not the two files share a name.
  set(_annotated [=[
#pragma once
namespace @_space@ {
[[using gentest: test("included")]] inline void included() {}
} // namespace @_space@
]=])
  foreach(_file IN ITEMS "tests/a.hpp|near" "sub/tests/a.hpp|same_name" "sub/tests/b.hpp|other_name" "gen/tests/c.hpp|include_root")
    string(REPLACE "|" ";" _file "${_file}")
    list(GET _file 1 _space)
    list(GET _file 0 _file)
    string(CONFIGURE "${_annotated}" _header_text @ONLY)
    gentest_fixture_write_file("${_root}/repeated_directory/${_file}" "${_header_text}")
  endforeach()
  foreach(_source_root IN ITEMS "" "--source-root;.")
    _gentest_cdr_scan(repeated_directory HEADER "tests/cases.hpp" CONTENT [=[
#pragma once
#include "a.hpp"
#include "../sub/tests/a.hpp"
#include "../sub/tests/b.hpp"
#include "../gen/tests/c.hpp"
]=]
      FLAGS "-I${_root}/repeated_directory/gen"
      CLANG_ARGS -std=c++20 "-I${_root}/repeated_directory/gen"
      CODEGEN_ARGS --quiet-clang ${_source_root} --compile-context-id "demo_target:tests/cases.hpp")
    _gentest_cdr_expect_success("repeated directory name")
    _gentest_cdr_expect_registered("repeated directory name"
      "#include \"tests/a.hpp\"" "#include \"sub/tests/a.hpp\"" "#include \"sub/tests/b.hpp\"" "#include \"tests/c.hpp\"")
    _gentest_cdr_expect_count("repeated directory name" "#include \"tests/" 2)
  endforeach()

  # Both locations should be relative, while the include retains its original spelling.
  set(_locations [=[
#pragma once
namespace loc {
[[gentest::test]] inline void first() {}
[[gentest::test]] inline void second() {}
}
]=])
  _gentest_cdr_scan(locations HEADER "pkg/src/cases.hpp" CONTENT "${_locations}"
    CODEGEN_ARGS --quiet-clang --source-root "${_root}/locations/pkg" --compile-context-id "demo_target:pkg/src/cases.hpp")
  _gentest_cdr_expect_success("repeated locations")
  _gentest_cdr_expect_count("repeated locations" [=[.file = "src/cases.hpp"]=] 2)
  _gentest_cdr_expect_count("declaring include" [=[#include "pkg/src/cases.hpp"]=] 1)

elseif(SCENARIO STREQUAL "placeholder_like_text")
  # User text that looks like a template placeholder is emitted as written.
  _gentest_cdr_scan(placeholders CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
#include <string_view>
namespace subst {
[[using gentest: test("name {{REGISTER_FN}} {{CASE_TABLES}}")]] inline void named() {}
[[using gentest: test("param"), parameters(text, "{{CASE_TABLES}}", "{{FIXTURE_REGISTRATIONS}}{{CASE_REGISTRATIONS}}")]]
inline void param(std::string_view text) { (void)text; }
} // namespace subst
]=])
  _gentest_cdr_expect_success("placeholder-like user text")
  _gentest_cdr_expect_registered("placeholder-like user text"
    "\"subst/name {{REGISTER_FN}} {{CASE_TABLES}}\"" "subst::param(\"{{CASE_TABLES}}\")"
    "subst::param(\"{{FIXTURE_REGISTRATIONS}}{{CASE_REGISTRATIONS}}\")"
    "namespace gentest::generated::register_tu_0000 {" "std::array<gentest::Case, 3> kCases")
  _gentest_cdr_expect_count("placeholder-like user text" "{{" 8)
  _gentest_cdr_expect_not_registered("placeholder-like user text" "{{FORWARD_DECLS}}" "{{TRAIT_DECLS}}" "{{WRAPPER_IMPLS}}")
elseif(SCENARIO STREQUAL "fallback_header_extensions")
  # Listed headers with an extension the clang driver does not know are still
  # compiled as C++ headers.
  foreach(_extension IN ITEMS inl ipp tpp HPP)
    _gentest_cdr_scan(${_extension} HEADER "cases.${_extension}" CODEGEN_ARGS --quiet-clang CONTENT [=[
#pragma once
namespace ext {
[[using gentest: test("listed")]] inline void listed() {}
} // namespace ext
]=])
    _gentest_cdr_expect_success("listed .${_extension} header")
    _gentest_cdr_expect_registered("listed .${_extension} header" "\"ext/listed\"" "cases.${_extension}\"")
  endforeach()
elseif(SCENARIO STREQUAL "gcc_only_options")
  # Clang has no such options. They come from a GCC build unless the recorded
  # compiler is Clang, where they are a mistake. The options after them stay.
  set(_flags -fprofile-abs-path -fanalyzer -aux-info declarations.txt -fcondition-coverage -DGCC_ONLY_OPTIONS=1)
  set(_content [=[
#pragma once
#if !defined(GCC_ONLY_OPTIONS)
#error "an ordinary option is missing"
#endif
namespace gcc_only {
[[using gentest: test("listed")]] inline void listed() {}
} // namespace gcc_only
]=])
  set(_compilers g++ gcc-16 arm-none-eabi-g++)
  if(NOT CMAKE_HOST_APPLE)
    # The system compiler of a Mac is Clang.
    list(APPEND _compilers /missing/bin/c++)
  endif()
  foreach(_compiler IN LISTS _compilers)
    string(MAKE_C_IDENTIFIER "${_compiler}" _case)
    _gentest_cdr_scan(${_case} COMPILER "${_compiler}" FLAGS ${_flags} CODEGEN_ARGS --quiet-clang CONTENT "${_content}")
    _gentest_cdr_expect_success("options of ${_compiler}")
    _gentest_cdr_expect_registered("options of ${_compiler}" "\"gcc_only/listed\"")
  endforeach()
  _gentest_cdr_scan(launcher COMPILER buildcache g++-16 FLAGS ${_flags} CODEGEN_ARGS --quiet-clang CONTENT "${_content}")
  _gentest_cdr_expect_success("options of g++-16 behind a launcher")
  _gentest_cdr_expect_registered("options of g++-16 behind a launcher" "\"gcc_only/listed\"")
  _gentest_cdr_scan(clang FLAGS -fprofile-abs-path -DGCC_ONLY_OPTIONS=1 CONTENT "${_content}")
  _gentest_cdr_expect_failure("unknown option of a Clang build" "unknown argument: '-fprofile-abs-path'")
elseif(SCENARIO STREQUAL "precompiled_header_options")
  # Codegen runs before the precompiled header exists. The build system also
  # force-includes its text, which must stay in effect.
  gentest_fixture_write_file("${_root}/pch.hpp" "#pragma once\n#define FROM_PRECOMPILED_HEADER 1\n")
  gentest_fixture_write_file("${_root}/listed.hpp" [=[
#pragma once
#if !defined(FROM_PRECOMPILED_HEADER) || !defined(AFTER)
#error "the text of the precompiled header or an ordinary option is missing"
#endif
namespace precompiled {
[[using gentest: test("listed")]] void listed();
} // namespace precompiled
]=])
  set(_text "${_root}/pch.hpp")
  set(_flags_cmake -Xclang -include-pch -Xclang "${_text}.pch" -Xclang -include -Xclang "${_text}")
  set(_flags_separate -include-pch "${_text}.pch" -include "${_text}")
  set(_flags_cl --driver-mode=cl "/Yu${_text}" "/Fp${_root}/pch.pch" "/FI${_text}" /TP)
  foreach(_case IN ITEMS cmake separate cl)
    _gentest_cdr_scan(${_case} HEADER cases.cpp FLAGS ${_flags_${_case}} -DAFTER=1 CODEGEN_ARGS --quiet-clang
      CONTENT "#include \"../listed.hpp\"\n")
    _gentest_cdr_expect_success("precompiled header of ${_case}")
    _gentest_cdr_expect_registered("precompiled header of ${_case}" "\"precompiled/listed\"")
  endforeach()

  # A file that the project built itself has no text beside it. Codegen has to
  # read the file, and here to report that it is missing.
  set(_own "${_root}/own.pch")
  set(_flags_own -include-pch "${_own}")
  set(_flags_own_forwarded -Xclang -include-pch -Xclang "${_own}" -Xclang -include -Xclang "${_text}")
  foreach(_case IN ITEMS own own_forwarded)
    _gentest_cdr_scan(${_case} HEADER cases.cpp FLAGS ${_flags_${_case}} -DAFTER=1 CONTENT "#include \"../listed.hpp\"\n")
    _gentest_cdr_expect_failure("precompiled header of ${_case}" "own.pch")
  endforeach()
else()
  message(FATAL_ERROR "Unknown SCENARIO '${SCENARIO}'")
endif()
