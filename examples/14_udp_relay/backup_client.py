"""Use a backup during an outage. Usage: backup_client.py PORT_FILE PRIMARY BACKUP RESUME"""
import pathlib
import socket
import sys

port_file = pathlib.Path(sys.argv[1])
primary = ("127.0.0.1", int(sys.argv[2]))
backup = ("127.0.0.1", int(sys.argv[3]))
resume = ("127.0.0.1", int(sys.argv[4]))

client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
client.bind(("127.0.0.1", 0))
partial = port_file.with_suffix(".tmp")
partial.write_text(str(client.getsockname()[1]))
partial.rename(port_file)


def expect_reply(server, request):
    reply, source = client.recvfrom(1024)
    if source != server or reply != b"reply to " + request:
        raise SystemExit(f"Unexpected reply from {source}: {reply!r}")


client.sendto(b"first", primary)
client.sendto(b"backup", backup)
expect_reply(backup, b"backup")

# The test starts this separate relay only once the primary link is back.
client.sendto(b"resume", resume)
expect_reply(resume, b"resume")

client.sendto(b"second", primary)
expect_reply(primary, b"second")
