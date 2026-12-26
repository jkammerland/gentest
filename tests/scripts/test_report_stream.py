"""Check complete machine reports and independently retained diagnostics."""
import csv
import io
import json
import os
import subprocess
import sys

from target_command import target_command


def check_stream_state(binary):
    # The state that a case leaves on std::cout must not change or drop the report.
    line = next(entry["line"] for entry in json.loads(
        subprocess.run(target_command(binary, "--list-json"), capture_output=True, text=True, timeout=30, check=True).stdout)
        if entry["name"] == "report_stream/stream_state")
    for fmt in ("json", "csv", "markdown", "table"):
        result = subprocess.run(target_command(binary, "--run=report_stream/stream_state", "--report-format=" + fmt, "--no-color"),
                                capture_output=True, text=True, timeout=30)
        assert result.returncode == 1 and "deliberate teardown failure" in result.stdout + result.stderr, result
        if fmt == "json":
            assert json.loads(result.stdout)["issues"][0]["line"] == line, result
        elif fmt == "csv":
            assert ["measured", "issues", "0", "line", "number", str(line)] in csv.reader(io.StringIO(result.stdout)), result
        else:
            assert "Benchmarks\n" in result.stdout, result


LISTINGS = ("--list", "--list-tests", "--list-json", "--list-benches", "--list-death", "--list-tags", "--list-selected")


def check_redirected_cout(binary):
    # Test discovery reads stdout, whatever the program does with std::cout.
    for option in LISTINGS:
        expected = subprocess.run(target_command(binary, option), capture_output=True, text=True, timeout=30)
        assert expected.returncode == 0 and (expected.stdout or option in ("--list-death", "--list-tags")), (option, expected)
        for change in ("--redirect-cout", "--disable-cout"):
            result = subprocess.run(target_command(binary, change, option), capture_output=True, text=True, timeout=30)
            assert (result.returncode, result.stdout) == (0, expected.stdout), (change, option, result)


def check_full_disk(binary):
    # Only a device that rejects writes can show whether the runner checks them.
    if not os.path.exists("/dev/full"):
        print("no /dev/full: failed writes to stdout were not checked")
        return
    commands = [["--run=report_stream/success", "--report-format=" + fmt] for fmt in ("json", "csv", "markdown", "table")]
    for option in ("--list", "--list-tests", "--list-json", "--list-benches", "--list-selected"):
        commands.append([option])
    for arguments in commands:
        with open("/dev/full", "wb") as full:
            result = subprocess.run(target_command(binary, *arguments, "--no-color"), stdout=full, stderr=subprocess.PIPE,
                                    text=True, timeout=30)
        expected = "listing" if arguments[0].startswith("--list") else "measured report"
        assert result.returncode == 1, (arguments, result)
        assert f"error: failed to write the {expected} to stdout" in result.stderr, (arguments, result)

        # A log file can hold both streams. The error message is lost then, but not the status.
        if arguments[-1].endswith(("=markdown", "=table")):
            continue
        with open("/dev/full", "wb") as full:
            both = subprocess.run(target_command(binary, *arguments, "--no-color"), stdout=full, stderr=full, timeout=30)
        assert both.returncode == 1, (arguments, both)


def main():
    binary = sys.argv[1]
    check_stream_state(binary)
    check_redirected_cout(binary)
    check_full_disk(binary)
    markers = ("shared setup marker", "local setup marker", "body marker", "worker marker",
               "local teardown marker", "shared teardown marker")
    for fmt in ("json", "csv"):
        for case in ("success", "failure"):
            for disabled in (False, True):
                args = [binary, "--run=report_stream/" + case,
                        "--report-format=" + fmt, "--no-color"]
                if disabled:
                    args.append("--without-default-sink")
                result = subprocess.run(target_command(*args), capture_output=True, text=True, timeout=30)
                assert result.returncode == (0 if case == "success" else 1), result
                if fmt == "json":
                    report = json.loads(result.stdout)
                    assert bool(report["issues"]) == (case == "failure"), report
                else:
                    rows = list(csv.reader(io.StringIO(result.stdout)))
                    assert rows[0] == ["report", "table", "row", "field", "type", "value"], rows
                    assert len(rows) > 1 and all(len(row) == 6 for row in rows), rows
                for marker in markers:
                    assert marker not in result.stdout, result.stdout
                    assert (marker in result.stderr) != disabled, result.stderr
                if case == "failure":
                    assert "deliberate teardown failure" in result.stderr, result.stderr

    # A blank line ends the last Markdown table before the run summary.
    result = subprocess.run(target_command(binary, "--run=report_stream/success", "--report-format=markdown", "--no-color"),
                            capture_output=True, text=True, timeout=30)
    assert result.returncode == 0 and "|\n\nSummary: passed 1/1;" in result.stdout, result

    for case in ("success", "failure"):
        result = subprocess.run(target_command(binary, "--run=report_stream/" + case, "--report-format=json",
                                 "--verify-restoration", "--no-color"),
                                capture_output=True, text=True, timeout=30)
        assert result.returncode == 0, result
        report, end = json.JSONDecoder().raw_decode(result.stdout.lstrip())
        assert bool(report["issues"]) == (case == "failure"), report
        assert "ordinary marker" in result.stdout.lstrip()[end:], result.stdout
        assert "ordinary marker" not in result.stderr, result.stderr
    print("machine report logging and restoration passed")


if __name__ == "__main__":
    main()
