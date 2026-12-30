"""Send five requests and retry each until its reply arrives. Usage: client.py PORT"""
import socket
import sys

server = ("127.0.0.1", int(sys.argv[1]))
client = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
client.settimeout(0.2)

for number in range(1, 6):
    request = b"request %d" % number
    reply = None
    while reply != b"reply to " + request:
        client.sendto(request, server)
        try:
            reply, _ = client.recvfrom(1024)
        except socket.timeout:
            print(f"retry {number}")
