"""Exercise runner results and the generated CTest protocol as a consumer."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from target_command import target_command


def main():
    binary, helper, cmake, ctest, supervisor = sys.argv[1:6]

    # Discovery and the CTest commands it emits must use the target's executor too.
    executor = ";".join(argument.replace(";", r"\;") for argument in target_command(binary)[:-1])

    def run(*args, expected=0):
        result = subprocess.run(target_command(binary, *args, "--no-color"), capture_output=True, text=True, timeout=30)
        assert result.returncode == expected, result
        return result.stdout + result.stderr

    run("--run=result_correctness/approx_special_values")
    for operation in range(9):
        text = run(f"--run=result_correctness/late_mock({operation})", expected=1)
        assert "Cannot configure mock" in text, text
        assert "before using" in text, text

    for name in ("runtime_skip", "static_skip"):
        run(f"--run=result_correctness/{name}")
        run(f"--run=result_correctness/{name}", "--skip-return-code=77", expected=77)
    run("--run=result_correctness/failure_then_skip", "--skip-return-code=77", expected=1)
    run("--run=result_correctness/skip_with_teardown_failure", "--skip-return-code=77", expected=1)

    # A skipped case had no chance to make the calls its mocks expect. Other failures still count.
    for name in ("skip_with_unmet_expectation", "skip_with_unmet_fixture", "skip_with_unmet_teardown",
                 "async_skip_with_unmet_expectation", "async_skip_with_unmet_fixture", "async_joined_skips_with_unmet_expectations"):
        text = run(f"--run=result_correctness/{name}", "--skip-return-code=77", expected=77)
        assert f"[ SKIP ] result_correctness/{name} :: unmet expectation" in text, text
    text = run("--run=result_correctness/skip_with_wrong_argument", "--skip-return-code=77", expected=1)
    assert "argument[0] mismatch for ::mocking::Calculator::compute: expected 1, got 2" in text, text
    missing_call = "expected 1 call(s) to ::mocking::Calculator::reset but observed 0"
    text = run("--run=result_correctness/swallowed_skip_with_unmet_expectation", "--skip-return-code=77", expected=1)
    assert missing_call in text, text

    # These mocks die before the catch, while the skip is still unwinding the body.
    for name in ("swallowed_skip_during_mock_destruction", "async_swallowed_skip_during_mock_destruction",
                 "swallowed_skip_before_another_skip_request"):
        text = run(f"--run=result_correctness/{name}", "--skip-return-code=77", expected=1)
        assert missing_call + " (expectation at tests/result_correctness/cases.cpp:" in text, text
        assert "context: before the catch" in text, text

    text = run("--run=result_correctness/saved_skip_before_another_skip_request", "--skip-return-code=77", expected=1)
    assert missing_call in text, text

    text = run("--run=result_correctness/swallowed_joined_skips", "--skip-return-code=77", expected=1)
    assert missing_call in text and "2 issue(s)" in text, text

    for order in ("true", "false"):
        text = run(f"--run=result_correctness/async_joined_swallowed_skip({order})", "--skip-return-code=77", expected=1)
        assert missing_call in text and "context: before the catch" in text, text
        assert "Skip requested: unmet expectation" in text, text
        assert "Skip requested: swallowed" not in text, text
        assert "1 issue(s)" in text, text

    text = run("--run=result_correctness/swallowed_skip_then_setup_error", "--skip-return-code=77", expected=1)
    assert "later setup error" in text and missing_call in text, text
    assert "body ran after setup failure" not in text, text

    for name in ("swallowed_skip_in_setup", "swallowed_skip_in_async_setup"):
        text = run(f"--run=result_correctness/{name}", "--skip-return-code=77", expected=1)
        assert f"[ BLOCKED ] result_correctness/{name}" in text, text
        assert "fixture setup failed: " + missing_call in text, text
        assert "body ran after setup failure" not in text, text

    for code in ("0", "1", "3", "256", "-1", "oops"):
        run("--skip-return-code=" + code, expected=1)

    with tempfile.TemporaryDirectory(prefix="gentest-results-") as directory:
        root = Path(directory)
        report = root / "results.xml"
        # A join delivers its selected result, but every explicit failure belongs to the case.
        run("--run=result_correctness/async_losing_exception")
        run("--run=result_correctness/async_caught_failure")
        for name in ("async_explicit_token_keeps_deadline", "async_empty_token_shields_wait", "async_moved_waits_are_reported"):
            run(f"--run=result_correctness/{name}")

        # Like skip and ASSERT, a blocked wait bypasses std::exception handlers.
        text = run("--run=result_correctness/async_blocked_despite_handler", expected=1)
        assert "[ BLOCKED ] result_correctness/async_blocked_despite_handler" in text, text
        assert "async promise was abandoned before completion" in text, text
        assert "handled an application error" not in text, text
        for name, messages in (
            ("async_failure_after_winner", ["lost race"]),
            ("async_failure_after_skip", ["after skip\nSkip requested: unavailable"]),
            ("async_joined_failures", ["first", "second"]),
        ):
            text = run(f"--run=result_correctness/{name}", "--skip-return-code=77", "--junit=" + str(report), expected=1)
            suite = ET.parse(report).getroot()
            assert suite.attrib["failures"] == "1" and suite.attrib["skipped"] == "0", text
            failures = [item.text for item in suite.findall("./testcase/failure")]
            assert sorted(failures) == ["FAIL() :: " + message for message in messages], text
            if name == "async_failure_after_winner":
                assert "received winning value" in text, text
            if name == "async_failure_after_skip":
                assert "Skip requested: unavailable" in text, text

        run("--run=result_correctness/pass", "--junit=" + str(report))
        assert ET.parse(report).getroot().attrib["tests"] == "1"
        for args in (("--filter=absent",), ("--filter=absent", "--kind=test"),
                     ("--kind=bench", "--filter=result_correctness/*", "--exclude=*_mock", "--report-format=json"),
                     ("--filter=absent", "--report-format=json"),
                     ("--filter=*body_death",)):
            report.write_text("stale evidence")
            run(*args, "--junit=" + str(report))
            suite = ET.parse(report).getroot()
            assert suite.attrib == {"name": "gentest", "tests": "0", "failures": "0", "skipped": "0", "errors": "0"}, suite.attrib
            assert not list(suite), list(suite)
        # Mock verification inside a measured call reports a failure instead of terminating (#262).
        measured = {
            "bench_late_unmet_mock": "expected 1 call(s) to ::mocking::Calculator::reset but observed 0",
            "bench_require_unwinds_mock": "bench require unwinds mock",
            "bench_satisfied_mock": None,
            "bench_unmet_mock": "expected 1 call(s) to ::mocking::Calculator::reset but observed 0",
            "jitter_unmet_mock": "expected 1 call(s) to ::mocking::Calculator::reset but observed 0",
        }
        # Zero target epoch time fixes calibration at one call, independently of host speed.
        text = run("--filter=result_correctness/*_mock", "--bench-min-epoch-time-s=0",
                   "--bench-warmup=1", "--junit=" + str(report), expected=1)
        assert "terminate" not in text, text
        assert "Summary: passed 1/5; failed 4;" in text, text
        suite = ET.parse(report).getroot()
        assert suite.attrib["tests"] == "5" and suite.attrib["failures"] == "4", suite.attrib
        cases = {item.attrib["name"]: item for item in suite.iter("testcase")}
        for name, message in measured.items():
            failure = cases["result_correctness/" + name].find("failure")
            if message is None:
                assert failure is None, ET.tostring(failure)
            else:
                assert failure is not None and message in failure.text, (name, failure)
                assert message in text, (name, text)

        report.write_text("preview sentinel")
        run("--list-selected", "--filter=absent", "--junit=" + str(report))
        assert report.read_text() == "preview sentinel"
        run("--filter=absent", "--junit=" + str(root), expected=1)
        run("--run=result_correctness/runtime_skip", "--skip-return-code=77", "--junit=" + str(root), expected=1)

        # Use the same discovery script and host supervisor that downstream projects run.
        config = root / "configure.cmake"
        config.write_text(f'''cmake_minimum_required(VERSION 3.31)
set(CMAKE_BINARY_DIR [==[{root}]==])
include([==[{helper}]==])
_gentest_write_discover_tests_script(script)
file(WRITE [==[{root / 'script.txt'}]==] "${{script}}")
''')
        subprocess.run([cmake, "-P", str(config)], check=True, capture_output=True, text=True)
        discover = (root / "script.txt").read_text()

        def discovery(filename, pattern, extra="", working_directory=None):
            command = [cmake, "-DTEST_EXECUTABLE=" + binary, "-DTEST_WORKING_DIR=" + str(working_directory or directory),
                       "-DTEST_EXECUTOR=" + executor, "-DTEST_SUPERVISOR=" + supervisor,
                       "-DCTEST_FILE=" + str(root / filename), "-DTEST_FILTER=" + pattern,
                       "-DTEST_EXTRA_ARGS=" + extra, "-DTEST_LIST=cases", "-P", discover]
            subprocess.run(command, check=True, capture_output=True, text=True)

        discovery("CTestTestfile.cmake", "result_correctness/*skip")
        result = subprocess.run([ctest, "--test-dir", directory, "--output-on-failure", "--output-junit", str(root / "ctest.xml")],
                                capture_output=True, text=True, timeout=30)
        assert result.returncode != 0, result  # failure_then_skip remains a failure.
        cases = {item.attrib["name"]: item for item in ET.parse(root / "ctest.xml").iter("testcase")}
        for name in ("runtime_skip", "static_skip"):
            assert cases["result_correctness/" + name].find("skipped") is not None, cases
        assert cases["result_correctness/failure_then_skip"].find("failure") is not None, cases

        supervisor_tmp = root / "supervisor-tmp"
        supervisor_tmp.mkdir()
        environment = {**os.environ, "TEST_TMPDIR": str(supervisor_tmp)}
        for name, extra, expected, *messages in (
            ("body_death", "", 0, "Death test passed"),
            ("body_death_77", "", 0, "Death test passed"),
            ("runtime_skip_death", "", 0, "[ SKIP ]"),
            ("swallowed_skip_death", "", 8, missing_call),
            ("skip_with_unmet_expectation_death", "", 0, "[ SKIP ]"),
            ("failure_before_skip_death", "", 8, "earlier hard failure"),
            ("async_death", "", 0, "Death test passed"),
            ("body_death", "--definitely-invalid", 8, "did not reach the selected test body"),
            ("setup_death", "", 8, "did not reach the selected test body"),
            ("default_factory", "", 8, "did not reach the selected test body", "input factory exited"),
            ("explicit_factory(exiting_factory())", "", 8, "did not reach the selected test body", "input factory exited"),
            ("implicit_conversion(DeathInput{})", "", 8, "did not reach the selected test body", "input conversion exited"),
            ("async_default_factory", "", 8, "did not reach the selected test body", "input factory exited"),
            ("async_conversion(DeathInput{})", "", 8, "did not reach the selected test body", "input conversion exited"),
            ("binding/bound_default(true)", "", 0, "Death test passed"),
            ("binding/bound_default(false)", "", 8, "exit code was 0"),
            ("binding/bound_template<>(true)", "", 0, "Death test passed"),
            ("binding/bound_template<>(false)", "", 8, "exit code was 0"),
            ("entered_with_input", "", 0, "Death test passed"),
            ("entered_async<int>(17)", "", 0, "Death test passed"),
            ("entered_async<int>(18)", "", 8, "exit code was 0", "[ PASS ] result_correctness/entered_async<int>(18)"),
            ("returns_normally", "", 8, "exit code was 0"),
            ("return_with_input", "", 8, "body completed without the expected termination"),
            ("async_return_with_input", "", 8, "body completed without the expected termination"),
            ("teardown_death", "", 8, "body completed without the expected termination"),
        ):
            discovery("CTestTestfile.cmake", "result_correctness/" + name, extra)
            result = subprocess.run([ctest, "--test-dir", directory, "-V", "--output-junit", str(root / "ctest.xml")],
                                    capture_output=True, text=True, timeout=30, env=environment)
            assert result.returncode == expected, result
            for message in messages:
                assert message in result.stdout + result.stderr, result
            if name in ("runtime_skip_death", "skip_with_unmet_expectation_death"):
                case = ET.parse(root / "ctest.xml").find(f".//testcase[@name='death/result_correctness/{name}']")
                assert case is not None and case.find("skipped") is not None, result
        readonly = root / "readonly-cwd"
        readonly.mkdir()
        os.chmod(readonly, 0o555)
        try:
            discovery("CTestTestfile.cmake", "result_correctness/body_death", working_directory=readonly)
            result = subprocess.run([ctest, "--test-dir", directory, "-V"], capture_output=True, text=True, timeout=30, env=environment)
            assert result.returncode == 0 and "Death test passed" in result.stdout + result.stderr, result
        finally:
            os.chmod(readonly, 0o755)
        assert not list(supervisor_tmp.iterdir())
    print("result correctness contract passed")


if __name__ == "__main__":
    main()
