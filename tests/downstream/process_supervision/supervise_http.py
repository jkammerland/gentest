"""Use the installed supervisor to run a standalone HTTP server."""

from contextlib import closing
from functools import partial
from http.client import HTTPConnection
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
import select
import signal
import socket
import subprocess
import sys
import tempfile


def serve(directory, report_port):
    handler = partial(SimpleHTTPRequestHandler, directory=directory)
    with ThreadingHTTPServer(("127.0.0.1", 0), handler) as server:
        with socket.create_connection(("127.0.0.1", int(report_port)), timeout=10) as report:
            Path(directory, "ready").touch(exist_ok=False)
            report.sendall(f"{server.server_port}\n".encode("ascii"))

            # Keep the report connection open while the server is alive. Losing
            # the test driver also lets the helper exit after a failed check.
            while True:
                readable, _, _ = select.select([server.socket, report], [], [], 30)
                if not readable or report in readable:
                    return
                server.handle_request()


def check_server(supervisor, mode):
    with tempfile.TemporaryDirectory(prefix="gentest-http-") as directory, socket.socket() as listener:
        work = Path(directory)
        payload = b"standalone server response\n"
        (work / "payload.txt").write_bytes(payload)

        # The helper reports its kernel-assigned port after publishing readiness.
        listener.bind(("127.0.0.1", 0))
        listener.listen(1)
        listener.settimeout(12)
        report_port = str(listener.getsockname()[1])
        command = [
            supervisor, "run", "--ready-file", str(work / "ready"),
            "--startup-timeout-ms", "10000", "--timeout-ms", "4000", "--",
            sys.executable, str(Path(__file__).resolve()), "--serve", directory, report_port,
        ]
        with subprocess.Popen(command, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE,
                              stderr=subprocess.STDOUT, text=True) as process:
            try:
                try:
                    report, _ = listener.accept()
                except socket.timeout as error:
                    if process.poll() is not None:
                        raise AssertionError(f"server exited before readiness\n{process.stdout.read()}") from error
                    raise

                with report:
                    report.settimeout(10)
                    with report.makefile("rb") as announcement:
                        port = int(announcement.readline(6))

                    with closing(HTTPConnection("127.0.0.1", port, timeout=3)) as client:
                        client.request("GET", "/payload.txt")
                        response = client.getresponse()
                        if response.status != 200 or response.read() != payload:
                            raise AssertionError(f"unexpected HTTP response with status {response.status}")

                    if mode == "kill":
                        process.kill()
                        expected = 1 if sys.platform == "win32" else -signal.SIGKILL
                        diagnostic = ""
                    elif mode == "interrupt":
                        process.terminate()
                        expected = 125
                        diagnostic = "interrupted by signal"
                    else:
                        expected = 124
                        diagnostic = "timed out after readiness"

                    output, _ = process.communicate(timeout=10)
                    if process.returncode != expected or diagnostic not in output:
                        raise AssertionError((mode, process.returncode, output))

                    # The live connection closes when the supervisor stops the service.
                    try:
                        if report.recv(1) != b"":
                            raise AssertionError("server still communicating after supervisor exit")
                    except ConnectionResetError:
                        # Windows may reset the connection when the job terminates.
                        pass
            finally:
                if process.poll() is None:
                    process.kill()


if __name__ == "__main__":
    if sys.argv[1] == "--serve":
        serve(*sys.argv[2:])
    else:
        check_server(sys.argv[1], "timeout")
        # On Windows terminate() and kill() both terminate the supervisor unconditionally.
        if sys.platform != "win32":
            check_server(sys.argv[1], "interrupt")
        check_server(sys.argv[1], "kill")
