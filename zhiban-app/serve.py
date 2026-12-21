#!/usr/bin/env python3
"""Optional local static server to preview zhiban-app on a phone or browser."""
import functools
import http.server
import os
import socket
import socketserver
import sys

PORT = int(sys.argv[1]) if len(sys.argv) > 1 else 8090
WWW_DIR = os.path.join(os.path.dirname(os.path.abspath(__file__)), "www")


def lan_ip():
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect(("223.5.5.5", 80))
        return s.getsockname()[0]
    except Exception:
        return "127.0.0.1"
    finally:
        s.close()


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, format, *args):
        pass


if __name__ == "__main__":
    handler = functools.partial(QuietHandler, directory=WWW_DIR)
    socketserver.TCPServer.allow_reuse_address = True
    with socketserver.TCPServer(("0.0.0.0", PORT), handler) as httpd:
        print(f"智伴助手 App 预览已启动: http://{lan_ip()}:{PORT}/", flush=True)
        httpd.serve_forever()
