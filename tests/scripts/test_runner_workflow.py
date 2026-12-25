"""Exercise runner output, exact failure commands, and printed shuffle replays."""

import csv
import io
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from target_command import target_command


ENV = dict(os.environ, NO_COLOR="1", GITHUB_ACTIONS="", GENTEST_NO_ASYNC_LIVE="1")


def run(binary, *args, expected=0):
    result = subprocess.run(target_command(binary, *args), capture_output=True, text=True, env=ENV, timeout=30)
    assert result.returncode == expected, (result.args, result.returncode, result.stdout, result.stderr)
    return result


def printed_command(command, expected):
    if os.name == "nt":
        invocation = ["powershell", "-NoProfile", "-Command", command + "; exit $LASTEXITCODE"]
    else:
        # Shell execution checks quoting too, while preserving cross-test emulators.
        prefix = target_command("__target__")[:-1]
        invocation = " ".join(shlex.quote(arg) for arg in prefix)
        invocation = (invocation + " " + command).lstrip()
    result = subprocess.run(invocation, shell=os.name != "nt", capture_output=True, text=True, encoding="utf-8", env=ENV, timeout=30)
    assert result.returncode == expected, (command, result.returncode, result.stdout, result.stderr)
    return result


def check_output(binary):
    result = run(binary, "--filter=workflow/sync/*", "--output=failures-only", "--no-color", expected=1)
    assert "[ PASS ]" not in result.stdout and "[ SKIP ]" not in result.stdout and "[ XFAIL ]" not in result.stdout, result
    assert "passing body marker" not in result.stdout + result.stderr, result
    assert "expected failure marker" not in result.stdout + result.stderr, result
    assert result.stderr.count("failing body marker") == 1, result
    assert result.stderr.count("failing worker marker") == 1, result
    assert result.stderr.count("unexpected pass marker") == 1, result
    assert "workflow deliberate failure" in result.stderr, result
    assert "[ FAIL ]" in result.stderr and "[ XPASS ]" in result.stderr, result
    assert "Summary: passed 1/5; failed 2; skipped 2; blocked 0; xfail 1; xpass 1." in result.stdout, result

    compact = run(binary, "--filter=workflow/sync/*", "--output=compact", "--no-color", expected=1)
    assert compact.stdout.startswith("F.sxF\nSummary:"), compact
    assert "passing body marker" not in compact.stdout + compact.stderr, compact
    assert compact.stderr.count("failing worker marker") == 1, compact

    passing = run(binary, "--run=workflow/sync/pass", "--log-output=failures", "--no-color")
    assert "[ PASS ]" in passing.stdout and "passing body marker" not in passing.stdout + passing.stderr, passing
    explicit_all = run(binary, "--run=workflow/sync/pass", "--output=failures-only", "--log-output=all", "--no-color")
    assert "passing body marker" in explicit_all.stdout and "[ PASS ]" not in explicit_all.stdout, explicit_all

    asynchronous = run(binary, "--filter=workflow/async/*", "--output=failures-only", "--repeat=2", expected=1)
    assert "passing async" not in asynchronous.stdout + asynchronous.stderr, asynchronous
    assert asynchronous.stderr.count("failing async before yield") == 2, asynchronous
    assert asynchronous.stderr.count("failing async after yield") == 2, asynchronous
    messages = re.findall(r"failing async (before|after) yield", asynchronous.stderr)
    assert messages == ["before", "after"] * 2, asynchronous
    assert "Summary: passed 2/4; failed 2;" in asynchronous.stdout, asynchronous
    assert "\x1b" not in asynchronous.stdout + asynchronous.stderr, asynchronous
    assert asynchronous.stderr.count("Rerun:") == 1, asynchronous

    restoration = run(binary, "--probe=restoration")
    assert restoration.stdout.count("passing body marker") == 1, restoration
    assert "passing async" not in restoration.stdout + restoration.stderr, restoration
    assert restoration.stderr.count("failing async before yield") == 2, restoration

    xpass = run(binary, "--probe=xpass", expected=1)
    assert "[ XPASS ] first" in xpass.stdout + xpass.stderr, xpass
    assert "second" not in xpass.stdout + xpass.stderr and "passed 0/1;" in xpass.stdout, xpass
    assert "worker release timed out" not in xpass.stdout + xpass.stderr, xpass

    cleanup = run(binary, "--probe=cleanup-xfail")
    assert "[ XFAIL ] first" in cleanup.stdout and "[ PASS ] second" in cleanup.stdout, cleanup
    assert "worker release timed out" not in cleanup.stdout + cleanup.stderr, cleanup

    blocked = run(binary, "--probe=blocked", expected=1)
    assert "[ BLOCKED ] blocked/case" in blocked.stderr and "deliberate unavailable fixture" in blocked.stderr, blocked
    assert blocked.stderr.count("fixture allocation marker") == 1, blocked
    assert "passing body marker" not in blocked.stdout + blocked.stderr, blocked
    assert "blocked 1;" in blocked.stdout, blocked


def check_empty_report_on_full_disk(binary):
    # A machine report without rows still has to reach its reader.
    empty = ["--kind=bench", "--exclude=*", "--report-format=json"]
    assert json.loads(run(binary, *empty).stdout)["issues"] == []
    if os.path.exists("/dev/full"):
        with open("/dev/full", "wb") as full:
            result = subprocess.run(target_command(binary, *empty), stdout=full, stderr=subprocess.PIPE, text=True, env=ENV, timeout=30)
        assert result.returncode == 1 and "error: failed to write the measured report to stdout" in result.stderr, result


def check_crash_output(binary):
    # stdout is a pipe here, so output that is still buffered when the process dies is lost.
    crash = run(binary, "--probe=crash", "--repeat=1", expected=7)
    assert re.sub(r" \(\d+ ms\)", "", crash.stdout).splitlines() == [
        "passing body marker", "[ PASS ] crash/a_pass", "[ SKIP ] crash/b_skipped", "last message before the crash",
    ], crash
    shuffled = run(binary, "--probe=crash", "--shuffle", expected=7)
    assert shuffled.stdout.startswith("Shuffle seed: ") and "\nReplay iteration: " in shuffled.stdout, shuffled

    measured = run(binary, "--probe=measured-crash", expected=7)
    assert "timed call marker" in measured.stdout, measured


def check_process_exit(binary):
    # std::exit(0) in code under test must not report the unfinished run as successful.
    for scenario, where in (("test", "in exit/b_exits"), ("async", "in exit/b_exits"), ("bench", "in exit/b_exits"),
                            ("worker", "during the test run")):
        result = run(binary, "--probe=exit", scenario, expected=1)
        assert f"gentest: fatal: the process called std::exit() {where}.\n" in result.stderr, (scenario, result)
        assert "[ FAIL ] exit/a_fails" in result.stderr and "buffered output" in result.stdout, (scenario, result)
        assert ("exit/c_later" in result.stdout) == (scenario == "bench") and "Summary:" not in result.stdout, (scenario, result)

    # The message lists what failed before and names a shared fixture whose hook exits. An exit during a log write must
    # not wait for the lock that the write holds.
    for scenario, where in (("failed", "exit/b_exits"), ("log-sink", "exit/b_exits"), ("log-write", "exit/b_exits"),
                            ("setup", "fixture setup exit/b_exits"), ("async-setup", "fixture setup exit/b_exits"),
                            ("async-teardown", "fixture teardown exit/b_exits")):
        result = run(binary, "--probe=exit", scenario, expected=1)
        _, _, message = result.stderr.partition(f"gentest: fatal: the process called std::exit() in {where}.\n")
        assert re.search(r"\n +Recorded failures:\n.*failure recorded before the exit\n$", message), (scenario, result)
        assert result.stderr.count("failure recorded before the exit") == 1 and "buffered output" in result.stdout, (scenario, result)
        assert "log sink destroyed" not in result.stderr, (scenario, result)

    # A finished run leaves later exits alone.
    after = run(binary, "--probe=exit", "after-run", expected=5)
    assert "fatal" not in after.stderr, after

    # A log sink can use a static of the application until the process ends.
    released = run(binary, "--probe=exit", "sink-release", expected=0)
    assert released.stderr == "log sink released first\n", released

    if os.name == "posix":
        forked = run(binary, "--probe=exit", "forked-child", expected=1)
        assert "fatal" not in forked.stderr and "Summary: passed 2/3; failed 1;" in forked.stdout, forked


def check_many_failures(binary):
    # The timeout in run() also rejects reports that compare every pair of failures.
    messages = [f"distinct failure {index}" for index in range(60000)]
    result = run(binary, "--probe=many-failures", "--no-color", expected=1)
    summary = [line.strip() for line in result.stdout.split("Failed tests:\n", 1)[1].splitlines()]
    assert summary[0].startswith("many/failures ("), summary[0]
    assert summary[1:60001] == messages, summary[1:5]
    assert summary[60001].startswith("many/measured ("), summary[60001]
    assert summary[60002].endswith(": " + messages[0]) and summary[60003:] == messages[1:], summary[60002:60005]

    measured = run(binary, "--probe=many-failures", "--kind=bench", "--report-format=json", expected=1)
    issues = [issue["message"] for issue in json.loads(measured.stdout)["issues"]]
    assert issues[0].endswith(": " + messages[0]) and issues[1:] == messages[1:], issues[:3]


def check_fixture_logs(binary):
    setup = ["setup before yield", "setup after yield"]
    teardown = ["teardown before yield", "teardown after yield"]
    markers = setup + ["passing body marker"] + teardown

    live = run(binary, "--probe=fixture-pass", "--log-output=all")
    assert [line for line in live.stdout.splitlines() if line in markers] == markers, live

    for option in ("--output=failures-only", "--log-output=failures"):
        for probe, expected_logs in (("pass", []), ("setup", setup), ("teardown", teardown)):
            result = run(binary, "--probe=fixture-" + probe, option, expected=1 if expected_logs else 0)
            assert all(marker not in result.stdout for marker in markers), result
            lines = [line.strip() for line in result.stderr.splitlines()]
            assert [line for line in lines if line in markers] == expected_logs, result


def check_reports(binary, directory):
    # The body creates the worker after its first message and joins it before its last.
    markers = ["failing body marker", "failing worker marker", "failing joined marker"]
    for mode in ("all", "failures"):
        allure = directory / mode
        logged = run(binary, "--filter=workflow/sync/fail*", "--log-output=" + mode,
                     "--allure-dir=" + str(allure), expected=1)
        stream = logged.stdout if mode == "all" else logged.stderr
        assert re.findall(r"failing \w+ marker", stream) == markers, logged
        attachments = list(allure.glob("*-logs-attachment.txt"))
        assert len(attachments) == 1, attachments
        assert attachments[0].read_text(encoding="utf-8").splitlines() == markers, logged

    for format_name in ("csv", "json"):
        result = run(binary, "--run=workflow/measured/failure", "--report-format=" + format_name,
                     "--output=failures-only", expected=1)
        if format_name == "json":
            report = json.loads(result.stdout)
            assert report["issues"], report
        else:
            rows = list(csv.reader(io.StringIO(result.stdout)))
            assert rows[0] == ["report", "table", "row", "field", "type", "value"], rows
            assert len(rows) > 1 and all(len(row) == 6 for row in rows), rows
        for marker in ("measured setup marker", "measured body marker", "measured teardown marker"):
            assert marker not in result.stdout and result.stderr.count(marker) == 1, result

    junit = directory / "captured.xml"
    result = run(binary, "--filter=workflow/async/*", "--output=failures-only", "--repeat=2",
                 "--junit=" + str(junit), expected=1)
    root = ET.parse(junit).getroot()
    cases = root.findall(".//testcase")
    assert len(cases) == 4 and sum(case.find("failure") is not None for case in cases) == 2, result
    assert "passing async" not in result.stdout + result.stderr, result

    # JUnit exports outcomes and failure text, independent of console presentation.
    ordinary_junit = directory / "ordinary.xml"
    run(binary, "--filter=workflow/async/*", "--repeat=2", "--junit=" + str(ordinary_junit), expected=1)

    def signature(report):
        return sorted((case.attrib["name"], case.attrib["classname"],
                       tuple(failure.text for failure in case.findall("failure")))
                      for case in report.findall(".//testcase"))

    assert signature(root) == signature(ET.parse(ordinary_junit).getroot()), result


def check_report_paths(binary, directory):
    # A relative path means the directory in which the run started, not where a case left it.
    start = directory / "start"
    (start / "junit").mkdir(parents=True)
    result = subprocess.run(target_command(os.path.abspath(binary), "--probe=directory", "--junit=junit/report.xml", "--allure-dir=allure",
                                           "--records=records", "--no-color"),
                            cwd=start, capture_output=True, text=True, env=ENV, timeout=30)
    assert result.returncode == 0, result
    root = ET.parse(start / "junit" / "report.xml").getroot()
    index = root.find(".//property[@name='gentest.records']").attrib["value"]
    assert json.loads((start / "junit" / index).read_text(encoding="utf-8"))["cases"][0]["name"] == "directory/leaves", index
    assert len(list((start / "records").glob("run-*"))) == 1, list(start.iterdir())
    assert len(list((start / "allure").glob("*-result.json"))) == 1, list(start.iterdir())


def check_shared_failures(binary, directory):
    junit = directory / "shared.xml"
    result = run(binary, "--probe=shared-failures", "--no-color", "--junit=" + str(junit), expected=1)
    errors = {name: next(text for text in result.stderr.split("gentest: ") if name in text.partition("\n")[0])
              for name in ("shared/setup", "shared/async_setup", "shared/creation", "shared/teardown", "shared/async_teardown")}
    summary = result.stdout.split("Failed tests:\n")[1]
    system_err = ET.parse(junit).getroot().findtext("system-err")

    # Every failure of a phase is shown, and the message that explains an exception comes first.
    for name in ("shared/setup", "shared/async_setup", "shared/creation"):
        assert 0 < errors[name].find("cannot reach the server") < errors[name].find("std::exception: null handle"), errors
    for name in ("shared/teardown", "shared/async_teardown"):
        assert 0 < errors[name].find("first cleanup failure") < errors[name].find("second cleanup failure"), errors
    for text, count in (("cannot reach the server", 3), ("null handle", 3), ("first cleanup failure", 2), ("second cleanup failure", 2)):
        assert result.stderr.count(text) == summary.count(text) == system_err.count(text) == count, (text, result, system_err)

    # A dependent case names one reason.
    blocked = re.findall(r"^\[ BLOCKED \] (.+) :: (.+) \(0 ms\)$", result.stdout, re.MULTILINE)
    assert sorted(name for name, _ in blocked) == ["shared/async_setup", "shared/creation", "shared/setup"], result
    assert all("std::exception: null handle" in reason for _, reason in blocked), result


def check_reruns(binary):
    inventory = json.loads(run(binary, "--list-json").stdout)
    failures = [item["name"] for item in inventory if "/fail[" in item["name"]]
    assert len(failures) == 2, failures
    for name in failures:
        failed = run(binary, "--run=" + name, "--no-color", expected=1)
        commands = re.findall(r"^Rerun: (.+)$", failed.stderr, re.MULTILINE)
        assert len(commands) == 1, failed
        if os.name != "nt":
            parsed = shlex.split(commands[0])
            assert parsed[1:] == ["--run=" + name, "--kind=test", "--no-color"], parsed
        rerun = printed_command(commands[0], expected=1)
        assert "Summary: passed 0/1; failed 1;" in rerun.stdout, rerun
        assert name in rerun.stderr, rerun

    # Even when just one duplicate matches a tag, a name-only rerun is ambiguous.
    for tags, count in (((), 4), (("--tag=failure-only",), 2)):
        ambiguous = run(binary, "--filter=duplicates/*", "--no-color", "--repeat=2", *tags, expected=1)
        assert f"/{count}; failed 2;" in ambiguous.stdout, ambiguous
        assert "Rerun:" not in ambiguous.stdout + ambiguous.stderr, ambiguous

    # Compare against observed failure order, independently of shuffle implementation.
    repeated = run(binary, "--filter=workflow/sync/*", "--shuffle", "--seed=2", "--repeat=3", "--no-color", expected=1)
    observed = re.findall(r"^\[ (?:FAIL|XPASS) \] (workflow/sync/\w+)", repeated.stderr, re.MULTILINE)
    hints = re.findall(r"^Rerun: .*?--run=(workflow/sync/\w+)", repeated.stderr, re.MULTILINE)
    assert len(observed) == 6 and set(observed) == {"workflow/sync/fail", "workflow/sync/xpass"}, repeated
    assert hints == list(dict.fromkeys(observed)), repeated


def case_order(output):
    return re.findall(r"^\[ PASS \] (shuffle/\S+) \(", output, re.MULTILINE)


def check_shuffle(binary):
    inventory = json.loads(run(binary, "--list-json").stdout)
    names = {item["name"] for item in inventory if item["name"].startswith("shuffle/")}
    assert names, inventory
    for base in (0, 2**64 - 1):
        result = run(binary, "--filter=shuffle/*", "--kind=test", "--shuffle", "--seed=" + str(base), "--repeat=3", "--no-color")
        seeds = [int(seed) for seed in re.findall(r"^Shuffle seed: (\d+) ", result.stdout, re.MULTILINE)]
        assert seeds == [(base + 0x9E3779B97F4A7C15 * index) % 2**64 for index in range(3)], result
        commands = re.findall(r"^Replay iteration: (.+)$", result.stdout, re.MULTILINE)
        assert len(commands) == 3, result
        order = case_order(result.stdout)
        assert len(order) == 3 * len(names), result
        iterations = [order[index:index + len(names)] for index in range(0, len(order), len(names))]
        assert len({tuple(iteration) for iteration in iterations}) == 3, iterations
        for iteration, command in zip(iterations, commands, strict=True):
            assert set(iteration) == names and len(iteration) == len(names), iteration
            groups = [name.split("/")[1] for name in iteration]
            assert groups == sorted(groups, key=("free", "suite_a", "suite_b", "global_a", "global_b").index), groups
            replay = printed_command(command, expected=0)
            assert case_order(replay.stdout) == iteration, (command, iteration, replay.stdout)
            assert "iteration 1/1" in replay.stdout, replay

    # An option-shaped case name passed as a separate value must survive replay.
    option_name = run(binary, "--run", "--seed", "--shuffle", "--seed=7", "--repeat", "2", "--no-color")
    commands = re.findall(r"^Replay iteration: (.+)$", option_name.stdout, re.MULTILINE)
    assert len(commands) == 2, option_name
    for command in commands:
        replay = printed_command(command, expected=0)
        assert "[ PASS ] --seed" in replay.stdout and "iteration 1/1" in replay.stdout, replay


def check_invalid_options(binary):
    for arguments, message in (
        (("--output=unknown",), "--output must be one of"),
        (("--output=",), "--output requires a non-empty value"),
        (("--output",), "--output requires a value"),
        (("--output=full", "--output=compact"), "duplicate --output"),
        (("--log-output=unknown",), "--log-output must be one of"),
        (("--log-output=",), "--log-output requires a non-empty value"),
        (("--log-output",), "--log-output requires a value"),
        (("--log-output=all", "--log-output=failures"), "duplicate --log-output"),
        # Single-valued options reject repetition instead of choosing a winner.
        (("--seed=1", "--seed=2"), "duplicate --seed"),
        (("--seed", "1", "--seed=1"), "duplicate --seed"),
        (("--repeat=1", "--repeat=2"), "duplicate --repeat"),
        (("--kind=test", "--kind=bench"), "duplicate --kind"),
        (("--bench-epochs=2", "--bench-epochs=3"), "duplicate --bench-epochs"),
        (("--bench-warmup=0", "--bench-warmup=1"), "duplicate --bench-warmup"),
        (("--bench-min-epoch-time-s=0", "--bench-min-epoch-time-s=1"), "duplicate --bench-min-epoch-time-s"),
        (("--bench-min-total-time-s=0", "--bench-min-total-time-s=1"), "duplicate --bench-min-total-time-s"),
        (("--bench-max-total-time-s=0", "--bench-max-total-time-s=1"), "duplicate --bench-max-total-time-s"),
        (("--jitter-bins=5", "--jitter-bins=6"), "duplicate --jitter-bins"),
        # Out-of-range counts are rejected, never adjusted silently.
        (("--repeat=0",), "--repeat must be between 1 and 1000000"),
        (("--repeat=1000001",), "--repeat must be between 1 and 1000000"),
        (("--bench-epochs=0",), "--bench-epochs must be at least 1"),
        # A huge histogram must fail at parse time, before anything is measured.
        (("--jitter-bins=0",), "--jitter-bins must be between 1 and 10000"),
        (("--jitter-bins=10001",), "--jitter-bins must be between 1 and 10000"),
        (("--jitter-bins=2147483647",), "--jitter-bins must be between 1 and 10000"),
    ):
        result = run(binary, *arguments, expected=1)
        assert message in result.stderr and not result.stdout, result


def main():
    binary = sys.argv[1]
    check_output(binary)
    check_crash_output(binary)
    check_process_exit(binary)
    check_many_failures(binary)
    check_empty_report_on_full_disk(binary)
    check_fixture_logs(binary)
    check_invalid_options(binary)
    run(binary, "--probe=debugger")
    check_shuffle(binary)
    with tempfile.TemporaryDirectory(prefix="gentest runner ' quoted ") as temporary:
        directory = Path(temporary)
        check_reports(binary, directory)
        check_report_paths(binary, directory)
        check_shared_failures(binary, directory)
        # The executable path itself needs shell quoting as well as case names.
        copied = directory / Path(binary).name
        shutil.copy2(binary, copied)
        check_reruns(copied)
    print("runner workflow contract passed")


if __name__ == "__main__":
    main()
