"""Verify the destinations of application and framework output."""

import errno
import json
import os
from pathlib import Path
import select
import subprocess
import sys
import tempfile
import time

from target_command import target_command


def environment(root):
    env = dict(os.environ, GENTEST_NO_ASYNC_LIVE="1")
    env.update(dict.fromkeys(("TMPDIR", "TMP", "TEMP"), str(root)))
    return env


def run(root, *args, status=0):
    command = target_command(sys.argv[1], "--no-color", *args)
    result = subprocess.run(command, env=environment(root), capture_output=True, text=True, encoding="utf-8", timeout=30)
    assert result.returncode == status, (command, result.returncode, result.stdout, result.stderr)
    return result


def check_terminal(root):
    import pty

    # A synchronous case uses the live renderer's immediate log path. Read
    # through EOF so the transcript is independent of renderer timing.
    command = target_command(
        sys.argv[1], "--kind=test", "--exclude=output_capture/assertion_failure", "--fail-on-empty", "--no-color"
    )
    env = dict(environment(root), GENTEST_NO_ASYNC_LIVE="0", GENTEST_ASYNC_LIVE="1", TERM="xterm")
    master, slave = pty.openpty()
    try:
        process = subprocess.Popen(command, env=env, stdout=slave, stderr=slave)
    except BaseException:
        os.close(master)
        raise
    finally:
        os.close(slave)

    data = bytearray()
    deadline = time.monotonic() + 30
    try:
        while True:
            ready, _, _ = select.select([master], [], [], max(0, deadline - time.monotonic()))
            assert ready, (command, data)
            try:
                chunk = os.read(master, 8192)
            except OSError as error:
                if error.errno == errno.EIO:
                    break
                raise
            if not chunk:
                break
            data.extend(chunk)
        assert process.wait(timeout=5) == 0, data
    finally:
        os.close(master)
        if process.poll() is None:
            process.kill()
            process.wait()

    assert b"\x1b[?25l" in data and b"\x1b[?25h" in data, data
    assert b"framework log during capture" in data and b"iostream out" not in data, data
    assert b"output_capture/async_log :: 1 log(s)" in data and b"async app output" not in data, data


def main(root):
    result = run(root, "--kind=test", "--exclude=output_capture/assertion_failure", "--fail-on-empty")
    assert "before capture" in result.stdout and "native stdout restored" in result.stdout, result
    assert "framework log during capture" in result.stdout and "stderr restored" in result.stderr, result
    assert "iostream out" not in result.stdout and "stdio err" not in result.stderr, result

    failure = run(root, "--run=output_capture/assertion_failure", status=1)
    assert "framework log from failed case" in failure.stdout and "failure inside capture" in failure.stderr, failure
    assert "captured bytes from failed case" not in failure.stdout, failure

    measured = run(root, "--run=output_capture/measured", "--kind=bench", "--report-format=json")
    json.loads(measured.stdout)
    assert "measurement setup log" in measured.stderr and "app stderr in measurement setup" not in measured.stderr, measured

    missing = run(root / "absent", "--run=output_capture/stream_writes", status=1)
    assert "before capture" in missing.stdout and "framework log during capture" not in missing.stdout, missing

    if os.name == "posix" and not json.loads(os.environ.get("GENTEST_TEST_EMULATOR_JSON", "[]")):
        check_terminal(root)
    assert not list(root.iterdir()), list(root.iterdir())


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        main(Path(directory).resolve())
