# SPDX-License-Identifier: GPL-3.0-only
"""Minimal ADB host-service fixture for the WinUI device manager."""
import pathlib
import socketserver
import sys

DEVICES = (
    b"ui-online\tdevice product:test model:Example_Phone transport_id:1\n"
    b"ui-unauthorized\tunauthorized transport_id:2\n"
    b"ui-offline\toffline transport_id:3\n"
)

class Handler(socketserver.StreamRequestHandler):
    def handle(self):
        prefix = self.rfile.read(4)
        if len(prefix) != 4:
            return
        try:
            command = self.rfile.read(int(prefix, 16))
        except ValueError:
            return
        if command == b"host:devices-l":
            self.wfile.write(b"OKAY" + f"{len(DEVICES):04x}".encode("ascii") + DEVICES)
        else:
            message = b"Unsupported UI test service"
            self.wfile.write(b"FAIL" + f"{len(message):04x}".encode("ascii") + message)

class Server(socketserver.ThreadingTCPServer):
    daemon_threads = True

if __name__ == "__main__":
    with Server(("127.0.0.1", 0), Handler) as server:
        pathlib.Path(sys.argv[1]).write_text(str(server.server_address[1]), encoding="ascii")
        server.serve_forever()
