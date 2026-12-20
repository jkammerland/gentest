cmake_minimum_required(VERSION 3.31)
project(discover_exact LANGUAGES NONE)
enable_testing()
include("${DISCOVER_HELPER}")

add_executable(probe IMPORTED)
set_target_properties(probe PROPERTIES IMPORTED_LOCATION "${PROBE}" TEST_LAUNCHER "${EXECUTOR}")
set(CMAKE_GENTEST_DISCOVER_TESTS_DISCOVERY_MODE PRE_TEST)

gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX control/)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX include/ EXTRA_ARGS --tag=fast)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX require-selection/ EXTRA_ARGS --tag=fast --fail-on-empty)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX exclude-tag/ EXTRA_ARGS --exclude-tag=slow)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX exclude-name/ EXTRA_ARGS --exclude=dec*)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX stale/ PROPERTIES ENVIRONMENT GENTEST_PROBE_HIDE_DECODE=1)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX conflicting/ EXTRA_ARGS --run=fallback/decode)
gentest_discover_tests(probe TEST_FILTER decode TEST_PREFIX listing/ EXTRA_ARGS --list-selected)

# Change only the execution inventory of a saved ordinary entry.
gentest_discover_tests(probe TEST_FILTER fallback/decode TEST_PREFIX changed/ EXTRA_ARGS --include-death
    PROPERTIES ENVIRONMENT GENTEST_PROBE_BECOME_DEATH=1)

gentest_discover_tests(probe TEST_FILTER terminate TEST_PREFIX control/ DEATH_EXPECT_SUBSTRING "entered terminating body")
gentest_discover_tests(probe TEST_FILTER terminate TEST_PREFIX include/ EXTRA_ARGS --tag=fast)
gentest_discover_tests(probe TEST_FILTER terminate TEST_PREFIX require-selection/ EXTRA_ARGS --tag=fast --fail-on-empty)

# Exercise CMake's built-in discovery with the same binary and selection rules.
if(COMMAND discover_tests)
    discover_tests(COMMAND probe
        DISCOVERY_ARGS --list-selected --kind=test
        DISCOVERY_MATCH "^(.+)$"
        TEST_NAME "native/\\1"
        TEST_ARGS "--gentest-run-exact=\\1" --skip-return-code=77 --exclude=decode
        TEST_PROPERTIES SKIP_RETURN_CODE 77 LABELS native)
    file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/native-enabled" "")
endif()
