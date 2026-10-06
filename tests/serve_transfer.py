#!/usr/bin/env python3
"""Optional LAN fixture for PSP sustained-transfer verification; no dependencies."""
import argparse
from http.server import BaseHTTPRequestHandler, HTTPServer
BODY = bytes(range(256)) * 4096
checksum = 2166136261
for byte in BODY:
    checksum = ((checksum ^ byte) * 16777619) & 0xffffffff
class Handler(BaseHTTPRequestHandler):
    def do_GET(self):
        if self.path != '/test.bin':
            self.send_error(404)
            return
        self.send_response(200)
        self.send_header('Content-Type', 'application/octet-stream')
        self.send_header('Content-Length', str(len(BODY)))
        self.end_headers()
        try:
            self.wfile.write(BODY)
        except (BrokenPipeError, ConnectionResetError):
            pass
if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--bind', default='127.0.0.1')
    parser.add_argument('--port', type=int, default=8080)
    args = parser.parse_args()
    print(f'GET /test.bin: {len(BODY)} body bytes, FNV {checksum:08x}', flush=True)
    HTTPServer((args.bind, args.port), Handler).serve_forever()
