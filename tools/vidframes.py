#!/usr/bin/env python3
"""Generate a sequence of 24-bit BMP frames and serve them over HTTP.

Each GET /video.bmp returns the next frame in the sequence (cycling).
Used by the vidplay QEMU scenario to demonstrate video playback.

Usage: python3 tools/vidframes.py [port] [num_frames] [width] [height]
"""
import os
import sys
import struct
import http.server
import socketserver

def make_bmp(w, h, frame_num):
    """Generate a 24-bit BMP with a moving colored rectangle."""
    # BMP header (54 bytes) + pixel data
    row_size = (w * 3 + 3) & ~3
    pixel_data_size = row_size * h
    file_size = 54 + pixel_data_size

    header = bytearray(54)
    header[0:2] = b'BM'
    struct.pack_into('<I', header, 2, file_size)
    struct.pack_into('<I', header, 10, 54)
    struct.pack_into('<I', header, 14, 40)
    struct.pack_into('<i', header, 18, w)
    struct.pack_into('<i', header, 22, h)
    struct.pack_into('<H', header, 26, 1)
    struct.pack_into('<H', header, 28, 24)
    struct.pack_into('<I', header, 30, 0)
    struct.pack_into('<I', header, 34, pixel_data_size)

    # Generate pixels: background color changes per frame, plus a moving bar
    pixels = bytearray(pixel_data_size)
    bg_r = (frame_num * 37) % 256
    bg_g = (frame_num * 73) % 256
    bg_b = (frame_num * 131) % 256
    bar_x = (frame_num * 7) % w
    bar_w = w // 4

    for y in range(h):
        for x in range(w):
            idx = (h - 1 - y) * row_size + x * 3
            if bar_x <= x < bar_x + bar_w:
                pixels[idx] = 255  # B
                pixels[idx+1] = 255  # G
                pixels[idx+2] = 255  # R
            else:
                pixels[idx] = bg_b
                pixels[idx+1] = bg_g
                pixels[idx+2] = bg_r

    return bytes(header) + bytes(pixels)

class Handler(http.server.BaseHTTPRequestHandler):
    frames = []
    idx = [0]

    def do_GET(self):
        if self.path == '/video.bmp' or self.path.startswith('/video.bmp'):
            frame = self.frames[self.idx[0] % len(self.frames)]
            self.idx[0] += 1
            self.send_response(200)
            self.send_header('Content-Type', 'image/bmp')
            self.send_header('Content-Length', str(len(frame)))
            self.end_headers()
            self.wfile.write(frame)
        else:
            self.send_response(404)
            self.end_headers()

    def log_message(self, *args):
        pass

def main():
    port = int(sys.argv[1]) if len(sys.argv) > 1 else 8080
    num_frames = int(sys.argv[2]) if len(sys.argv) > 2 else 8
    w = int(sys.argv[3]) if len(sys.argv) > 3 else 64
    h = int(sys.argv[4]) if len(sys.argv) > 4 else 48

    Handler.frames = [make_bmp(w, h, i) for i in range(num_frames)]
    print(f"Serving {num_frames} frames ({w}x{h}) on port {port}", file=sys.stderr)

    with socketserver.TCPServer(("", port), Handler) as httpd:
        httpd.serve_forever()

if __name__ == '__main__':
    main()
EOF
chmod +x tools/vidframes.py
echo "written"