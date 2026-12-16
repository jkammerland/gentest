"""Read the cases and skip states from built consumer comparison binaries."""

from __future__ import annotations

import json
import subprocess
import tempfile
import xml.etree.ElementTree as ET
from pathlib import Path


def run_inventory(executable: Path, framework: str, env: dict[str, str]) -> list[tuple[str, bool]]:
    def run(*options: str) -> str:
        return subprocess.run(
            [str(executable), *options], cwd=executable.parent, env=env, text=True, stdout=subprocess.PIPE, check=True
        ).stdout

    if framework == "gentest":
        run()
        return [(case["name"], case["skipped"]) for case in json.loads(run("--list-json"))]
    if framework == "doctest":
        run()
        # Include skipped cases in the inventory without executing them.
        listing = ET.fromstring(run("--list-test-cases", "--no-skip", "--reporters=xml"))
        return [(case.attrib["name"], case.attrib["skipped"] == "true") for case in listing.findall("TestCase")]
    if framework in ("catch2", "boost_ut"):
        # Check the cases that ran. Suite totals can count assertions instead of cases.
        report = ET.fromstring(run("--reporter", "junit"))
        cases = []
        for case in report.iter("testcase"):
            name = case.attrib["name"]
            skipped = case.find("skipped") is not None or case.get("skipped", "0") != "0"
            # Catch2 emits failure elements, Boost.UT records counts on each case.
            failed = case.find("failure") is not None or case.find("error") is not None
            if failed or case.get("status") == "FAILED" or any(int(case.get(k, "0")) for k in ("errors", "failures")):
                raise ValueError(f"{name} failed")
            cases.append((name, skipped))
        return cases
    if framework == "gtest":
        # GTEST_SKIP() is only visible after the case runs.
        with tempfile.TemporaryDirectory() as tmp:
            report = Path(tmp) / "tests.json"
            run(f"--gtest_output=json:{report}")
            suites = json.loads(report.read_text(encoding="utf-8"))["testsuites"]
        cases = []
        for suite in suites:
            for case in suite["testsuite"]:
                name = suite["name"] + "." + case["name"]
                if case["result"] not in ("COMPLETED", "SKIPPED"):
                    raise ValueError(f"{name} did not run")
                cases.append((name, case["result"] == "SKIPPED"))
        return cases
    raise ValueError(f"Unknown framework {framework}")


def check_inventory(label: str, expected: list[tuple[str, bool]], actual: list[tuple[str, bool]]) -> None:
    if not expected or len({name for name, _ in expected}) != len(expected):
        raise ValueError(f"{label}: empty or duplicate reference inventory")
    if sorted(actual) != sorted(expected):
        raise ValueError(
            f"{label}: expected {len(expected)} cases, got {len(actual)}. "
            f"Missing {set(expected) - set(actual)}, unexpected {set(actual) - set(expected)}"
        )
