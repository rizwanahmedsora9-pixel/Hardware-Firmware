#!/usr/bin/env python3
"""Static server for the firmware simulator.

Serves the repository checkout (the page needs both sim/ and the built image in
build/), binds 0.0.0.0 so a container preview can reach it, and disables caching
because the whole point is to look at the image you just built.

    python3 sim/serve.py [port]
"""
from __future__ import annotations

import functools
import http.server
import os
import socketserver
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

MIME = {
    ".html": "text/html; charset=utf-8",
    ".js": "text/javascript; charset=utf-8",
    ".mjs": "text/javascript; charset=utf-8",
    ".css": "text/css; charset=utf-8",
    ".json": "application/json",
    ".png": "image/png",
    ".bin": "application/octet-stream",
    ".map": "application/json",
    ".md": "text/markdown; charset=utf-8",
}


class Handler(http.server.SimpleHTTPRequestHandler):
    def end_headers(self):
        self.send_header("Cache-Control", "no-store, must-revalidate")
        self.send_header("Access-Control-Allow-Origin", "*")
        super().end_headers()

    def do_GET(self):
        if self.path in ("/", "/index.html"):
            self.send_response(302)
            self.send_header("Location", "/sim/ui.html")
            self.end_headers()
            return
        super().do_GET()

    def guess_type(self, path):
        ext = os.path.splitext(path)[1].lower()
        return MIME.get(ext, "application/octet-stream")

    def log_message(self, fmt, *args):
        # One line per request is noise at 60 fps; only report failures.
        if args and str(args[1]).startswith(("4", "5")):
            sys.stderr.write("%s - %s\n" % (self.address_string(), fmt % args))


def main() -> int:
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8000
    if not os.path.exists(os.path.join(ROOT, "build/llvm/ali_m3510c_fw.bin")):
        print("warning: build/llvm/ali_m3510c_fw.bin is missing — run `make llvm` first",
              file=sys.stderr)

    handler = functools.partial(Handler, directory=ROOT)
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.ThreadingTCPServer(("0.0.0.0", port), handler) as httpd:
        print(f"simulator at http://127.0.0.1:{port}/sim/ui.html  (serving {ROOT})")
        httpd.serve_forever()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
