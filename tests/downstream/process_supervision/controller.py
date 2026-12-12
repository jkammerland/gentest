"""Run from the consumer build directory.

python /path/to/controller.py /prefix/bin/gentest_supervise ctest -R '^service/client/first$'
"""

import os
from pathlib import Path
import subprocess
import sys
import tempfile
import time


def serve(work):
    (work / "ready").touch(exist_ok=False)
    request = work / "request"
    while not (work / "stop").exists():
        if request.exists():
            word = request.read_text()
            request.unlink()
            reply = work / "response.pending"
            reply.write_text("invalid" if (work / "fail-client").exists() else word.upper())
            reply.rename(work / "response")
        time.sleep(0.01)
    (work / "stopped").touch()


def launch(work, supervisor):
    return subprocess.Popen([
        supervisor, "run", "--ready-file", work / "ready", "--startup-timeout-ms", "10000",
        "--timeout-ms", "30000", "--stop-file", work / "stop", "--grace-ms", "3000",
        "--", sys.executable, Path(__file__).resolve(), "--serve", work,
    ])


def run(work, supervisor, ctest, *, interrupt=None):
    # All CTest entries share the build directory. Use a fresh relative
    # pathname so the C++ clients need no platform-specific path conversion.
    env = dict(os.environ, SERVICE_TEST_DIR=work.name)
    service = None
    with subprocess.Popen(ctest, env=env) as suite:
        try:
            while suite.poll() is None:
                if interrupt is not None and interrupt.exists():
                    if service is None or service.poll() is not None or (work / "stop").exists():
                        raise RuntimeError("service was not running when CTest was interrupted")
                    suite.kill()
                    suite.wait(timeout=5)
                    break

                if service is None and (work / "start").exists():
                    service = launch(work, supervisor)
                if service is not None and service.poll() is not None:
                    result = work / ("retired" if service.returncode == 0 else "failed")
                    if not result.exists():
                        result.touch()
                time.sleep(0.01)
        finally:
            if suite.poll() is None:
                suite.kill()
            # Even if CTest exits without scheduling cleanup, retain ownership
            # until the supervisor has retired the service.
            if service is not None and service.poll() is None:
                (work / "stop").touch()
                try:
                    service.wait(timeout=8)
                except subprocess.TimeoutExpired:
                    service.kill()
                    service.wait()
                    raise

    if service is not None and (service.returncode != 0 or not (work / "stopped").exists()):
        raise RuntimeError("missing graceful service shutdown")
    return suite.returncode


if __name__ == "__main__":
    if sys.argv[1] == "--serve":
        serve(Path(sys.argv[2]))
    else:
        with tempfile.TemporaryDirectory(dir=".") as scratch:
            sys.exit(run(Path(scratch), sys.argv[1], sys.argv[2:]))
