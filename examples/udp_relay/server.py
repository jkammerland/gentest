"""Reply to every request. Usage: server.py PORT_FILE"""
import pathlib
import socket
import sys

port_file = pathlib.Path(sys.argv[1])
server = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
server.bind(("127.0.0.1", 0))

# Rename the finished file, so the test never reads half a number.
partial = port_file.with_suffix(".tmp")
partial.write_text(str(server.getsockname()[1]))
partial.rename(port_file)

while True:
    request, client = server.recvfrom(1024)
    server.sendto(b"reply to " + request, client)
