"""Check measured exits, samples, and written reports for each public runner invocation."""
import json
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from target_command import target_command


def check_case(binary, root, name, kind, diagnostic, allure_enabled, *, min_epoch=0, expected_samples=None):
    case = f"measured_outcomes/{name}"
    records = root / "records"
    junit = root / "result.xml"
    allure = root / "allure"
    extra = ["--allure-dir=" + str(allure)] if allure_enabled else []
    run = subprocess.run(target_command(
        binary, "--run=" + case, "--report-format=json", "--junit=" + str(junit), "--records=" + str(records),
        "--bench-epochs=3", "--bench-warmup=0", f"--bench-min-epoch-time-s={min_epoch}",
        "--bench-min-total-time-s=0", "--bench-max-total-time-s=0", *extra,
    ), capture_output=True, text=True, timeout=30)
    failed = diagnostic is not None
    assert run.returncode == int(failed), (case, run)
    report = json.loads(run.stdout)
    summary, = (table for table in report["tables"] if table["id"] == kind + ".summary")
    rows = summary["rows"]

    # Each writer must preserve the outcome even when a usable timing sample exists.
    suite = ET.parse(junit).getroot()
    occurrence, = suite.iter("testcase")
    assert occurrence.attrib["name"] == case, (case, suite.attrib)
    assert int(suite.attrib["failures"]) == int(failed), (case, suite.attrib)
    index, = records.glob("*/index.json")
    recorded, = json.loads(index.read_text())["cases"]
    assert (recorded["name"], recorded["outcome"]) == (case, "fail" if failed else "pass"), recorded
    if allure_enabled:
        result_file, = allure.glob("*-result.json")
        result = json.loads(result_file.read_text(encoding="utf-8"))
        assert (result["name"], result["status"]) == (case, "failed" if failed else "passed"), result

        if failed:
            assert diagnostic in result["statusDetails"]["message"], result

    if expected_samples is not None:
        for key, value in (("attempted_calls", 4), ("completed_samples", expected_samples)):
            prop = occurrence.find(f"properties/property[@name='gentest.property.{key}']")
            assert prop is not None and prop.get("value") == str(value), (case, key, ET.tostring(occurrence))

    if failed:
        issue, = report["issues"]
        failure = occurrence.find("failure")
        assert failure is not None and diagnostic in failure.text and "call failed" in failure.text, (case, failure)
        assert issue["name"] == case and diagnostic in issue["message"] and not rows, (case, report)
    else:
        row, = rows
        assert row["samples"] == 1 and report["issues"] == [], (case, report)
        if name == "supplied_ok":
            assert row["median_ns_per_item"] == 1_000_000, row


def run_reports(binary, root, case, *extra):
    run = subprocess.run(target_command(
        binary, "--run=" + case, "--report-format=json", "--junit=" + str(root / "result.xml"), "--github-annotations",
        "--records=" + str(root / "records"), "--bench-epochs=1", "--bench-warmup=0", "--bench-min-epoch-time-s=0", *extra,
    ), capture_output=True, text=True, timeout=30)
    occurrence, = ET.parse(root / "result.xml").getroot().iter("testcase")
    index, = (root / "records").glob("*/index.json")
    recorded, = json.loads(index.read_text())["cases"]
    return run, json.loads(run.stdout), occurrence, recorded["outcome"]


def check_several_failures(binary, root, kind, phases, allure_enabled):
    # Like an ordinary case, a measured case reports each failure. The first line names the failed phases.
    case = f"measured_outcomes/{kind}_several({phases})"
    allure = root / "allure"
    run, report, occurrence, outcome = run_reports(binary, root, case, *(["--allure-dir=" + str(allure)] if allure_enabled else []))
    failed = [name for bit, name in ((1, "call"), (2, "teardown")) if phases & bit]
    assert run.returncode == int(bool(failed)) and outcome == ("fail" if failed else "pass"), run

    messages = [failure.text for failure in occurrence.iter("failure")]
    assert len(messages) == (1 + len(failed) if failed else 0), messages
    if failed:
        assert "+".join(failed) + " failed for " + case in messages[0], messages
        assert all(f"first {name} failure" in messages[0] for name in failed), messages
        second = {"call": "mocking::Calculator::reset", "teardown": "second teardown failure"}
        assert all(second[name] in message for name, message in zip(failed, messages[1:])), messages
    assert [issue["message"] for issue in report["issues"]] == messages, report

    # Each failure keeps its own location.
    annotations = [line for line in run.stderr.splitlines() if line.startswith("::error ")]
    assert len(annotations) == len(messages), run
    lines = [line.split("line=")[1].split(",")[0] for line in annotations]
    assert len(set(lines)) == len(lines), annotations
    assert all(run.stderr.count(message) >= 1 for message in messages), run

    if allure_enabled:
        result_file, = allure.glob("*-result.json")
        attachment, = (item for item in json.loads(result_file.read_text(encoding="utf-8"))["attachments"] if item["name"] == "logs")
        logs = (allure / attachment["source"]).read_text(encoding="utf-8").splitlines()
        assert logs[0] == "call message" and logs[-1] == "teardown message", logs
        assert logs.count("teardown message") == 1 and len(logs) == (2 if kind == "bench" or phases & 1 else 3), logs


def check_expected_failure(binary, root, case, outcome, reason, allure_enabled):
    allure = root / "allure"
    run, report, occurrence, recorded = run_reports(
        binary, root, "measured_outcomes/" + case, "--skip-return-code=77", *(["--allure-dir=" + str(allure)] if allure_enabled else []))
    assert recorded == outcome, (case, recorded, run)
    # An expected failure must not turn into the status of a run in which everything was skipped.
    assert run.returncode == {"xfail": 0, "xpass": 1, "skip": 77}[outcome], (case, run)
    assert f"[ {outcome.upper()} ] measured_outcomes/{case} :: {reason} (" in run.stderr, (case, run)

    issue, = report["issues"]
    assert issue["message"] == f"{outcome.upper()}: {reason}" and all(not table["rows"] for table in report["tables"]), (case, report)
    failures = [failure.text for failure in occurrence.iter("failure")]
    skipped = [element.attrib["message"] for element in occurrence.iter("skipped")]
    assert failures == (["xpass: " + reason] if outcome == "xpass" else []), (case, failures)
    assert skipped == {"xfail": ["xfail: " + reason], "xpass": [], "skip": [reason]}[outcome], (case, skipped)
    assert ("::error " in run.stderr) == (outcome == "xpass"), (case, run)
    if allure_enabled:
        result_file, = allure.glob("*-result.json")
        result = json.loads(result_file.read_text(encoding="utf-8"))
        assert result["status"] == ("failed" if outcome == "xpass" else "skipped"), result
        assert ({"name": "xfail", "value": reason} in result["labels"]) == (outcome == "xfail"), result


def check_expected_failure_totals(binary):
    def summary(*args):
        run = subprocess.run(target_command(
            binary, *args, "--bench-epochs=1", "--bench-min-epoch-time-s=0", "--no-color",
        ), capture_output=True, text=True, timeout=30)
        return run.returncode, next(line for line in run.stdout.splitlines() if line.startswith("Summary: "))

    # The unexpected pass comes first in each kind.
    pattern = "--filter=measured_outcomes/*_xfail(*"
    assert summary(pattern) == (1, "Summary: passed 0/6; failed 2; skipped 4; blocked 0; xfail 4; xpass 2.")
    assert summary(pattern, "--fail-fast") == (1, "Summary: passed 0/1; failed 1; skipped 0; blocked 0; xfail 0; xpass 1.")


if __name__ == "__main__":
    binary, allure_flag = sys.argv[1:]
    assert allure_flag in ("0", "1")
    empty = "measured call failed without a diagnostic"
    mismatch = "argument[0] mismatch"
    for name, kind, diagnostic in (
        ("supplied_empty", "bench", empty),
        ("calibrated_empty", "bench", empty),
        ("jitter_empty", "jitter", empty),
        ("bench_noexcept_mismatch", "bench", mismatch),
        ("jitter_noexcept_mismatch", "jitter", mismatch),
        ("ordinary_mismatch", "bench", mismatch),
        ("swallowed_skip", "bench", "expected 1 call(s) to ::mocking::Calculator::reset but observed 0"),
        ("noexcept_match", "bench", None),
        ("supplied_ok", "bench", None),
    ):
        with tempfile.TemporaryDirectory() as directory:
            check_case(binary, Path(directory), name, kind, diagnostic, allure_flag == "1")

    for kind in ("bench", "jitter"):
        for phases in range(4):
            with tempfile.TemporaryDirectory() as directory:
                check_several_failures(binary, Path(directory), kind, phases, allure_flag == "1")

    for case, outcome, reason in (
        ("bench_xfail(0)", "xpass", "BUG-123"), ("bench_xfail(1)", "xfail", "BUG-123"), ("bench_xfail(2)", "xfail", "BUG-123"),
        ("jitter_xfail(0)", "xpass", "BUG-123"), ("jitter_xfail(1)", "xfail", "BUG-123"), ("jitter_xfail(2)", "xfail", "BUG-123"),
        ("bench_xfail_in_call(false)", "xpass", "BUG-456"), ("bench_xfail_in_call(true)", "xfail", "BUG-456"),
        ("bench_xfail_then_skip", "skip", "not on this machine"),
    ):
        with tempfile.TemporaryDirectory() as directory:
            check_expected_failure(binary, Path(directory), case, outcome, reason, allure_flag == "1")
    check_expected_failure_totals(binary)

    for kind in ("bench", "jitter"):
        # With single-call epochs, call 4 follows calibration and two valid samples.
        # A large target instead puts call 4 first in a four-call calibration batch.
        for skip_after, min_epoch, samples in (("true", 0, 2), ("false", 0, 2), ("false", 1e9, 0)):
            with tempfile.TemporaryDirectory() as directory:
                check_case(binary, Path(directory), f"{kind}_deferred({skip_after})", kind, mismatch,
                           allure_flag == "1", min_epoch=min_epoch, expected_samples=samples)
