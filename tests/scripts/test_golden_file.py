"""Check golden comparisons and approval through the test executable."""

from concurrent.futures import ThreadPoolExecutor
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import xml.etree.ElementTree as ET

from target_command import target_command


CI_VARIABLES = ("CI", "GITHUB_ACTIONS", "CODEX_CI")


def run(root, *args, status=0, ci=None):
    env = {key: value for key, value in os.environ.items() if key not in CI_VARIABLES}
    env.update(dict.fromkeys(("TMPDIR", "TEMP", "TMP"), str(root / "tmp")))
    if ci:
        env[ci] = "true"
    command = target_command(sys.argv[1], *args)
    result = subprocess.run(command, cwd=root, env=env, capture_output=True, text=True, encoding="utf-8", timeout=30)
    output = result.stdout + result.stderr
    assert result.returncode == status, (command, result.returncode, output)
    return output


def check_review_workflow(root):
    baseline = root / "baseline.txt"
    candidate_bytes = b"header\nreceived\n"
    case = "--run=golden_file/compareOutput"

    output = run(root, case, "--junit=report.xml", "--no-color", status=1)
    assert "baseline file is missing" in output and "EXPECT_GOLDEN_FILE" in output, output
    report = ET.parse(root / "report.xml")
    assert report.find(".//testcase/failure") is not None, output
    prop = report.find(".//testcase/properties/property[@name='gentest.property.comparison_completed']")
    assert prop is not None and prop.get("value") == "true", output

    saved, = (root / "tmp").iterdir()
    actual = saved / "output.txt"
    assert actual.read_bytes() == candidate_bytes and str(saved) in output, output
    assert not baseline.exists()

    for ci in CI_VARIABLES:
        output = run(root, "--approve-golden", str(actual), baseline.name, status=1, ci=ci)
        assert "approval is disabled in CI" in output and not baseline.exists(), output
    output = run(root, "--approve-golden", str(actual), baseline.name, "--no-color", status=1)
    assert "on its own" in output and not baseline.exists(), output

    run(root, "--approve-golden", str(actual), baseline.name)
    assert baseline.read_bytes() == candidate_bytes
    run(root, case, "--no-color", ci="CI")
    assert set((root / "tmp").iterdir()) == {saved}

    baseline.write_bytes(b"header\nprevious\n")
    output = run(root, case, "--no-color", status=1, ci="CI")
    assert "first difference at line 2, column 1 (byte 7)" in output, output
    assert r'- baseline "previous\n"' in output and r'+ actual   "received\n"' in output, output
    assert baseline.read_bytes() == b"header\nprevious\n"

    current, = set((root / "tmp").iterdir()) - {saved}
    run(root, "--approve-golden", str(current / "output.txt"), baseline.name, status=1, ci="CI")
    assert baseline.read_bytes() == b"header\nprevious\n"

    run(root, "--approve-golden", str(current / "output.txt"), baseline.name)
    assert baseline.read_bytes() == candidate_bytes
    run(root, case, "--no-color")


def check_comparisons(root):
    actual = root / "actual.txt"
    baseline = root / "baseline.txt"
    case = "--run=golden_file/compareFiles"

    for produced, expected, difference in (
        (b"", b"", ""),
        (b"line\n", b"line\r\n", "first difference at line 1, column 5 (byte 4)"),
        (b"line\n", b"line", "first difference at line 1, column 5 (byte 4)"),
        (b"one\nsecond", b"one\n", "<end of file>"),
        (b"a\0\xff", b"a\0\xfe", "first difference at line 1, column 3 (byte 2)"),
        (b"prefix\n" + b"x" * 9000 + b"Y", b"prefix\n" + b"x" * 9000 + b"Z", "line 2, column 9001 (byte 9007)"),
    ):
        actual.write_bytes(produced)
        baseline.write_bytes(expected)
        output = run(root, case, "--no-color", status=1 if difference else 0)
        if difference:
            assert difference in output, output
        if len(produced) > 9000:
            assert 'Z"' in output and 'Y"' in output, output
        assert actual.read_bytes() == produced and baseline.read_bytes() == expected

    actual.unlink()
    output = run(root, case, "--no-color", status=1)
    assert "actual file is missing" in output, output
    before = baseline.read_bytes()
    run(root, "--approve-golden", actual.name, baseline.name, status=1)
    assert baseline.read_bytes() == before


def check_approval_paths(root):
    first = root / "actual output \u96ea.txt"
    second = root / "other output.txt"
    baseline = root / "approved \u96ea.txt"
    candidates = {first: b"one\n" * 4096, second: b"two\n" * 4096}
    for path, contents in candidates.items():
        path.write_bytes(contents)

    # Concurrent approvals may finish in either order. The baseline must be
    # one complete candidate and both original files must remain available.
    with ThreadPoolExecutor(max_workers=2) as pool:
        approvals = [pool.submit(run, root, "--approve-golden", path.name, baseline.name) for path in candidates]
        for approval in approvals:
            approval.result()
    assert baseline.read_bytes() in candidates.values()
    assert all(path.read_bytes() == contents for path, contents in candidates.items())
    assert not list(root.glob(".gentest-golden-*"))

    rejected = root / "tmp"
    output = run(root, "--approve-golden", first.name, rejected.name, status=1)
    assert "baseline must be a regular file" in output and rejected.is_dir(), output
    absent = root / "missing parent"
    run(root, "--approve-golden", first.name, str(absent / "baseline.txt"), status=1)
    assert not absent.exists()

    if os.name != "nt":
        link = root / "baseline link.txt"
        link.symlink_to(baseline)
        before = baseline.read_bytes()
        run(root, "--approve-golden", second.name, link.name, status=1)
        assert link.is_symlink() and baseline.read_bytes() == before


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory).resolve()
        (root / "tmp").mkdir()
        check_review_workflow(root)
        check_comparisons(root)
        check_approval_paths(root)
