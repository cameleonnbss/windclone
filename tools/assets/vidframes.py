#!/usr/bin/env python3
"""Serve the WindClone video/image fixtures over HTTP for QEMU scenarios.

The video decoder in /bin/vidplay reads real Motion-JPEG containers that the
kernel fetched from the network: demo.mp4 (MP4/MJPEG), demo.avi (RIFF AVI) and
demo.mjpeg (raw JPEG sequence).  A small HTML page also points at them and at
demo.jpg so the browser can detect the video and open the player.

Usage: python3 tools/assets/vidframes.py [port] [media_dir]
"""
import http.server
import os
import socketserver
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
DEFAULT_DIR = os.path.normpath(os.path.join(HERE, "..", "..", "rootfs", "media"))

DEMO_HTML = b"""<!doctype html>
<html><head><title>WindClone Video Demo</title></head>
<body><h1>WindClone Video Demo</h1>
<p>Vraies videos MJPEG servies sur le reseau local de QEMU.</p>
<video src="/demo.mp4"><source src="/demo.mp4" type="video/mp4"></video>
<ul>
<li><a href="/demo.mp4">Telecharger demo.mp4</a></li>
<li><a href="/demo.mjpeg">Telecharger demo.mjpeg</a></li>
<li><a href="/demo.avi">Telecharger demo.avi</a></li>
</ul>
</body></html>
"""


class Handler(http.server.SimpleHTTPRequestHandler):
    def do_GET(self):
        if self.path in ("/", "/video.html"):
            body = DEMO_HTML
            self.send_response(200)
            self.send_header("Content-Type", "text/html; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        super().do_GET()

    def log_message(self, fmt, *args):
        pass


def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    media_dir = sys.argv[2] if len(sys.argv) > 2 else DEFAULT_DIR

    class Server(socketserver.ThreadingTCPServer):
        allow_reuse_address = True

    handler = lambda *a, **kw: Handler(*a, directory=media_dir, **kw)  # noqa: E731
    with Server(("127.0.0.1", port), handler) as httpd:
        print("Serving %s on port %d" % (media_dir, port), file=sys.stderr)
        httpd.serve_forever()


if __name__ == "__main__":
    main()
