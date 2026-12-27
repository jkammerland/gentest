"""Verify readiness and process ownership without a Gentest child runner."""

from contextlib import ExitStack
import os
from pathlib import Path
import socket
import subprocess
import sys
import tempfile


def helper(*args):
    return [sys.executable, str(Path(__file__).resolve()), *args]


def wait_for_parent(port, role, ready_file=None):
    # Keep one connection per process open. The supervisor must close both
    # through process cleanup at the deadline.
    with socket.create_connection(("127.0.0.1", int(port)), timeout=10) as peer, ExitStack() as children:
        if ready_file is not None:
            children.enter_context(subprocess.Popen(helper("--wait", port, "D")))
        peer.sendall(role.encode("ascii"))

        if ready_file is not None:
            if peer.recv(1) != b"R":
                return 2
            Path(ready_file).touch(exist_ok=False)

        peer.settimeout(None)
        peer.recv(1)
    return 2


def command(supervisor, ready_file, program, startup_ms=10000, work_ms=250):
    return [
        supervisor, "run", "--ready-file", str(ready_file), "--startup-timeout-ms", str(startup_ms),
        "--timeout-ms", str(work_ms), "--", *program,
    ]


def check_timeout_cleanup(supervisor, ready_file):
    with socket.socket() as listener:
        listener.bind(("127.0.0.1", 0))
        listener.listen(2)
        listener.settimeout(10)
        port = str(listener.getsockname()[1])

        program = helper("--wait", port, "C", str(ready_file))
        with subprocess.Popen(command(supervisor, ready_file, program), stdout=subprocess.PIPE,
                              stderr=subprocess.PIPE, text=True) as process, ExitStack() as peers:
            try:
                # Observe both processes before the helper publishes readiness.
                active = {}
                for _ in range(2):
                    peer = peers.enter_context(listener.accept()[0])
                    peer.settimeout(10)
                    active[peer.recv(1)] = peer
                if set(active) != {b"C", b"D"}:
                    raise AssertionError(f"unexpected readiness connections: {active.keys()}")
                active[b"C"].sendall(b"R")

                stdout, stderr = process.communicate(timeout=10)
                if process.returncode != 124 or "timed out after readiness" not in stderr or not ready_file.is_file():
                    raise AssertionError((process.returncode, stdout, stderr))
                for peer in active.values():
                    try:
                        if peer.recv(1) != b"":
                            raise AssertionError("supervised process still communicating after the deadline")
                    except ConnectionResetError:
                        # Windows can reset connections when a job is terminated.
                        pass
            finally:
                if process.poll() is None:
                    process.kill()


def check_stop(supervisor, root):
    for mode in ("cooperate", "ignore", "starting"):
        ready = root / (mode + "-ready")
        stop = root / (mode + "-stop")
        program = helper("--service", str(ready), str(stop), mode)
        args = command(supervisor, ready, program, work_ms=20000)
        args[2:2] = ["--stop-file", str(stop), "--grace-ms", "2000" if mode == "cooperate" else "250"]
        with subprocess.Popen(args, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) as process:
            try:
                if process.stdout.readline() != "ready\n" or ready.is_file() != (mode != "starting"):
                    raise AssertionError("service failed to start")
                stop.touch(exist_ok=False)
                output, error = process.communicate(timeout=10)
                if mode == "cooperate":
                    if process.returncode != 0 or output != "stopped\n":
                        raise AssertionError((process.returncode, output, error))
                elif process.returncode != 124 or "exceeded stop grace period" not in error:
                    raise AssertionError((process.returncode, output, error))
            finally:
                if process.poll() is None:
                    process.kill()

        ready.unlink(missing_ok=True)
        rejected = subprocess.run(args, capture_output=True, text=True, timeout=10)
        if rejected.returncode != 125 or "stop file already exists" not in rejected.stderr or ready.exists():
            raise AssertionError("stale stop file must prevent launch")


    if sys.platform != "win32":
        alias = root / "alias"
        alias.symlink_to(root, target_is_directory=True)
        ready = root / "shared"
        args = command(supervisor, ready, helper("--service", str(ready), str(ready), "cooperate"))
        args[2:2] = ["--stop-file", str(alias / "shared"), "--grace-ms", "250"]
        rejected = subprocess.run(args, capture_output=True, text=True, timeout=10)
        if rejected.returncode != 125 or "must be distinct" not in rejected.stderr:
            raise AssertionError("aliased markers accepted")


def main(supervisor):
    with tempfile.TemporaryDirectory() as work:
        root = Path(work)
        ready = root / "prêt file"
        literal = 'quoted " argument\\'
        program = helper("--ready-exit", str(ready), literal, "0")
        result = subprocess.run(command(supervisor, ready, program), input="parent input\n", text=True,
                                capture_output=True, timeout=15)
        if result.returncode != 0 or result.stdout != literal + "\nparent input\n" or result.stderr != "child stderr\n":
            raise AssertionError((result.returncode, result.stdout, result.stderr))
        if not ready.is_file():
            raise AssertionError("the supervisor removed the caller's readiness file")

        def check(marker, program, code, message, **timeouts):
            run = subprocess.run(command(supervisor, marker, program, **timeouts), input="", text=True,
                                 capture_output=True, timeout=15)
            if run.returncode != code or message not in run.stderr:
                raise AssertionError((marker.name, run.returncode, run.stdout, run.stderr))

        missing = [str(root / "missing executable")]
        check(ready, missing, 125, "readiness file already exists")
        check(root / "never created", missing, 125, "launch supervised command")
        check(root / "early exit", [sys.executable, "-c", "raise SystemExit(7)"], 1, "status 7 before readiness")
        failed = root / "ready but failed"
        check(failed, helper("--ready-exit", str(failed), literal, "9"), 1, "status 9")
        wait = [sys.executable, "-c", "import threading\nthreading.Event().wait()"]
        check(root / "silent startup", wait, 124, "timed out waiting for readiness", startup_ms=250)
        check_timeout_cleanup(supervisor, root / "ready then blocked")
        check_stop(supervisor, root)


if __name__ == "__main__":
    if sys.argv[1] == "--service":
        import threading
        _, _, ready, stop, mode = sys.argv
        if mode != "starting":
            Path(ready).touch(exist_ok=False)
        print("ready", flush=True)
        event = threading.Event()
        if mode != "cooperate":
            event.wait()
        while not Path(stop).is_file():
            event.wait(0.01)
        print("stopped")
        sys.exit(0)
    if sys.argv[1] == "--wait":
        sys.exit(wait_for_parent(*sys.argv[2:]))
    if sys.argv[1] == "--ready-exit":
        _, _, marker, literal, status = sys.argv
        print(literal)
        print(sys.stdin.readline(), end="")
        print("child stderr", file=sys.stderr)
        sys.stdout.flush()
        sys.stderr.flush()
        Path(marker).touch(exist_ok=False)
        os._exit(int(status))
    main(sys.argv[1])
