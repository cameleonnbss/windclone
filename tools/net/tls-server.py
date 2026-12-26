#!/usr/bin/env python3
"""Serve one directory over TLS 1.2 for the WindClone test harness.

The kernel's TLS client speaks exactly one suite:
TLS_ECDHE_RSA_WITH_AES_128_GCM_SHA256 over P-256. This server is pinned to the
same thing - TLS 1.2 only, that one cipher - so a guest that completes the
handshake has really negotiated what the release claims, instead of relying on
a server that would have accepted almost anything.

    tls-server.py <port> <directory> <cert.pem> <key.pem>

The certificate in tools/net/tls/ is self-signed. That is deliberate: the kernel
does not validate a chain in this release, and the log says so. The test can
therefore only prove what the kernel actually does - the peer owns the key in
the certificate it presented, and the Finished messages agree on the derived
keys - and it must not pretend to prove more.

SPDX-License-Identifier: MIT
"""
import http.server
import os
import socketserver
import ssl
import sys


def main():
    port, directory, cert, key = sys.argv[1:5]
    reqlog = sys.argv[5] if len(sys.argv) > 5 else None
    ctx = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
    ctx.minimum_version = ssl.TLSVersion.TLSv1_2
    ctx.maximum_version = ssl.TLSVersion.TLSv1_2
    ctx.set_ciphers("ECDHE-RSA-AES128-GCM-SHA256")
    ctx.load_cert_chain(cert, key)

    os.chdir(directory)

    class Handler(http.server.SimpleHTTPRequestHandler):
        def log_message(self, fmt, *args):
            if reqlog:
                with open(reqlog, "a") as fh:
                    fh.write((fmt % args) + "\n")

    class Server(socketserver.ThreadingMixIn, http.server.HTTPServer):
        daemon_threads = True

    httpd = Server(("127.0.0.1", int(port)), Handler)
    httpd.socket = ctx.wrap_socket(httpd.socket, server_side=True)
    httpd.serve_forever()


if __name__ == "__main__":
    main()
