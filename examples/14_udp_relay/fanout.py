"""Publish from A through B to C, D and E. Usage: fanout.py NAME PORT_FILE [PORT ...]"""
import pathlib
import socket
import sys

name = sys.argv[1]
port_file = pathlib.Path(sys.argv[2])
addresses = [("127.0.0.1", int(port)) for port in sys.argv[3:]]

peer = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
peer.bind(("127.0.0.1", 0))
partial = port_file.with_suffix(".tmp")
partial.write_text(str(peer.getsockname()[1]))
partial.rename(port_file)

if name == "A":
    helper, resume = addresses
    for frame in (b"1 red", b"2 blue"):
        peer.sendto(frame, helper)

        # The test starts this relay after restoring C's links.
        if peer.recvfrom(1024) != (frame, resume):
            raise SystemExit(f"A: expected acknowledgment of {frame!r}")

elif name == "B":
    c, d, e, resume = addresses
    for pending in ({d, e}, {c, d, e}):
        frame = peer.recv(1024)
        for subscriber in (c, d, e):
            peer.sendto(frame, subscriber)

        # Acknowledgments can arrive in any order, once per subscriber.
        while pending:
            reply, source = peer.recvfrom(1024)
            if reply != frame or source not in pending:
                raise SystemExit(f"B: unexpected acknowledgment {reply!r} from {source}")
            pending.remove(source)
        peer.sendto(frame, resume)

    for subscriber in (c, d, e):
        peer.sendto(b"end", subscriber)

else:
    expected = (b"2 blue", b"end") if name == "C" else (b"1 red", b"2 blue", b"end")
    for frame in expected:
        received, helper = peer.recvfrom(1024)
        if received != frame:
            raise SystemExit(f"{name}: expected {frame!r}, got {received!r}")
        if frame != b"end":
            peer.sendto(received, helper)
