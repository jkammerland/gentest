"""Check the discovered fixture and its CTest scheduling in a relocated consumer."""

import json
import os
from pathlib import Path
import signal
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from controller import run


def check_locks(ctest):
    listing = subprocess.check_output([*ctest, "--show-only=json-v1"])
    for case in json.loads(listing)["tests"]:
        if case["name"].startswith("service/client/"):
            properties = {item["name"]: item["value"] for item in case["properties"]}
            if properties.get("RESOURCE_LOCK") != ["mailbox"]:
                raise AssertionError(case)


def check(supervisor, ctest, *, failure=None, full=False, omit_cleanup=False):
    with tempfile.TemporaryDirectory(dir=".") as scratch:
        work = Path(scratch)
        report = work / "results.xml"
        command = [*ctest, "--output-on-failure", "--no-tests=error", "--output-junit", report, "-j", "2"]
        if not full:
            command.extend(["-R", "^service/client/first$"])
        if omit_cleanup:
            command.extend(["-FC", "^worker$"])
        if failure:
            (work / failure).touch()

        status = run(work, supervisor, command)
        cases = {case.get("name"): case for case in ET.parse(report).iter("testcase")}
        results = {name: case.get("status") for name, case in cases.items()}
        expected = {"service/start": "run", "service/client/first": "run", "service/stop": "run"}
        if full:
            expected.update({"service/client/second": "run", "supervise_http_server": "run"})
        if failure == "fail-setup":
            expected.update({"service/start": "fail", "service/client/first": "notrun"})
        if failure == "fail-client":
            expected["service/client/first"] = "fail"
        if omit_cleanup:
            del expected["service/stop"]
        if results != expected or (status == 0) != (failure is None):
            raise AssertionError((status, results, expected, report.read_text()))

        # A crash or failure for an unrelated reason must not satisfy a negative case.
        if failure == "fail-setup" and "injected setup failure" not in cases["service/start"].findtext("system-out", ""):
            raise AssertionError(report.read_text())
        if failure == "fail-client" and "invalid" not in cases["service/client/first"].findtext("system-out", ""):
            raise AssertionError(report.read_text())

        entered = sorted(path.name for path in work.glob("entered-*"))
        clients = [] if failure == "fail-setup" else ["entered-first"]
        if full:
            clients.append("entered-second")
        if entered != clients or (work / "published").exists() != (failure != "fail-setup"):
            raise AssertionError(f"unexpected client execution: {entered}")
        if not (work / "stopped").exists():
            raise AssertionError("service failed to acknowledge shutdown")
        if (work / "retired").exists() == omit_cleanup:
            raise AssertionError("unexpected cleanup acknowledgement")

        if failure == "fail-setup":
            # Cleanup must remain safe if repeated after a partial setup.
            subprocess.run([*ctest, "-R", "^service/stop$", "--no-tests=error", "--output-on-failure"],
                           env=dict(os.environ, SERVICE_TEST_DIR=work.name), check=True, timeout=20)


def check_interruption(supervisor, ctest):
    with tempfile.TemporaryDirectory(dir=".") as scratch:
        work = Path(scratch)
        script = Path(__file__).with_name("interrupt.cmake").resolve()
        command = [*ctest, f"-DCTEST_BINARY_DIRECTORY={Path.cwd().as_posix()}", "-S", script, "-V"]
        status = run(work, supervisor, command, interrupt=work / "interrupt")
        expected = 1 if sys.platform == "win32" else -signal.SIGKILL
        if status != expected or not (work / "interrupt").exists() or not (work / "entered-first").exists():
            raise AssertionError(f"failed to interrupt CTest after a live client (status {status})")
        if (work / "retired").exists() or not (work / "stopped").exists():
            raise AssertionError("controller failed to stop the service after CTest was killed")


if __name__ == "__main__":
    supervisor, ctest = sys.argv[1], sys.argv[2:]
    check_locks(ctest)
    check(supervisor, ctest, full=True)
    check(supervisor, ctest)
    check(supervisor, ctest, failure="fail-setup")
    check(supervisor, ctest, failure="fail-client")
    check(supervisor, ctest, omit_cleanup=True)
    check_interruption(supervisor, ctest)
