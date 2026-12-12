import os
import socket
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory(prefix="gentest process ") as root, socket.socket() as listener:
    listener.bind(("127.0.0.1", 0))
    listener.listen(1)
    listener.settimeout(30)
    command = [sys.argv[1], root, str(listener.getsockname()[1]), os.environ.get("SystemRoot", "")]
    with subprocess.Popen(command, env=dict(os.environ, SHOULD_NOT_INHERIT="1")) as owner:
        try:
            # The root waits for this handshake before exiting. Verify descendant
            # retirement independently of the captured output and owner status.
            with listener.accept()[0] as peer:
                peer.settimeout(5)
                if peer.recv(1) != b"R":
                    raise AssertionError("missing descendant handshake")
                peer.sendall(b"A")
                try:
                    if peer.recv(1):
                        raise AssertionError("unexpected data after retirement")
                except ConnectionResetError:
                    # Terminating a Windows job can reset open connections.
                    pass
            if owner.wait(timeout=10) != 0:
                raise AssertionError(f"process owner failed with {owner.returncode}")
        finally:
            if owner.poll() is None:
                owner.kill()
