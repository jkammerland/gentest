"""Verify the destinations of application and framework output."""

from concurrent.futures import ThreadPoolExecutor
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


def terminal_output(command, env):
    import pty

    # macOS can discard unread output on the last slave close. Keep it open
    # and put a marker behind all the child's writes while the reader drains.
    marker = os.urandom(16).hex().encode("ascii")

    def mark_exit(process, writer):
        status = process.wait()
        written = writer.write(marker)
        assert written == len(marker), written
        return status

    data = bytearray()
    deadline = time.monotonic() + 30
    master, slave = pty.openpty()
    # Close the reader before joining the waiter so even a full terminal
    # cannot block the marker write during timeout cleanup.
    with os.fdopen(slave, "wb", 0) as writer, ThreadPoolExecutor(1) as waiter, os.fdopen(master, "rb", 0) as reader:
        process = subprocess.Popen(command, env=env, stdout=writer, stderr=writer)
        try:
            status = waiter.submit(mark_exit, process, writer)
            while not data.endswith(marker):
                remaining = deadline - time.monotonic()
                ready, _, _ = select.select([reader], [], [], max(0, remaining))
                assert remaining > 0 and ready, (command, data)
                chunk = reader.read(8192)
                assert chunk, (command, data)
                data.extend(chunk)
            result = status.result(timeout=5)
            assert result == 0, (result, data)
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
    return data[:-len(marker)]


def check_terminal(root):
    # A synchronous case uses the live renderer's immediate log path.
    command = target_command(
        sys.argv[1], "--kind=test", "--exclude=output_capture/assertion_failure", "--fail-on-empty", "--no-color"
    )
    env = dict(environment(root), GENTEST_NO_ASYNC_LIVE="0", GENTEST_ASYNC_LIVE="1", TERM="xterm")
    data = terminal_output(command, env)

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
