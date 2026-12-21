#!/usr/bin/env python3
"""
Wireless deployment, audio helper setup, and boot autostart script for zhiban_ui -> Zhiban 1X.
"""

import functools
import http.server
import os
import socket
import socketserver
import sys
import tempfile
import threading
import time

ROBOT_IP = sys.argv[1] if len(sys.argv) > 1 else "192.168.31.33"
TELNET_PORT = 23

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
BINARY_PATH = os.path.join(BASE_DIR, "build", "zhiban_ui")
MP_CLI_PATH = os.path.join(BASE_DIR, "build", "mp_cli")
WEBAPP_PATH = os.path.abspath(os.path.join(BASE_DIR, "..", "zhiban-app", "www", "index.html"))

SAMPLE_BOOK = """《山海经·选段》与自定义电子书说明

一、如何添加更多电子书
只需将 UTF-8 编码的 .txt 文件放到机器人的 /mnt/udisk/books/ 目录下即可。
例如通过 telnet 或 xwebd 文件管理上传小说文本。

二、智伴 1X 硬件规格
- CPU: Actions OWL 四核 ARM Cortex-A5 (900MHz)
- 屏幕: 3.97 寸 480x800 电容触摸屏 (RGB565 双缓冲)
- 内存: ~56MB RAM
- 用户数据盘: /mnt/udisk (约 56MB 可用空间)

三、《逍遥游》节选
北冥有鱼，其名为鲲。鲲之大，不知其几千里也；
化而为鸟，其名为鹏。鹏之背，不知其几千里也；
怒而飞，其翼若垂天之云。
"""


def get_lan_ip(target_ip):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    try:
        s.connect((target_ip, TELNET_PORT))
        return s.getsockname()[0]
    finally:
        s.close()


class QuietHandler(http.server.SimpleHTTPRequestHandler):
    def log_message(self, format, *args):
        pass


def start_http_server(serve_dir):
    handler = functools.partial(QuietHandler, directory=serve_dir)
    httpd = socketserver.TCPServer(("0.0.0.0", 0), handler)
    port = httpd.server_address[1]
    t = threading.Thread(target=httpd.serve_forever, daemon=True)
    t.start()
    return httpd, port


def telnet_run(host, port, cmd, timeout=15):
    s = socket.create_connection((host, port), timeout=timeout)
    s.settimeout(1.5)
    buf = b""
    try:
        while True:
            chunk = s.recv(4096)
            if not chunk:
                break
            buf += chunk
            if b"# " in buf:
                break
    except socket.timeout:
        pass

    # Format string avoids echoing the literal completion token in the command line
    s.sendall((cmd + '; printf "\\n__ZB_CMD_%s:%d\\n" "DONE__" $?\n').encode("utf-8"))
    out = b""
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            chunk = s.recv(4096)
            if not chunk:
                break
            out += chunk
            if b"\n__ZB_CMD_DONE__:" in out or b"\r\n__ZB_CMD_DONE__:" in out:
                break
        except socket.timeout:
            continue
    s.close()
    return out.decode("utf-8", errors="replace")


def main():
    for p in (BINARY_PATH, MP_CLI_PATH):
        if not os.path.isfile(p):
            print(f"Error: binary not found at {p}")
            sys.exit(1)

    lan_ip = get_lan_ip(ROBOT_IP)
    print(f"Mac LAN IP: {lan_ip} -> Robot IP: {ROBOT_IP}")

    with tempfile.TemporaryDirectory() as tmpdir:
        for src, name in ((BINARY_PATH, "zhiban_ui"), (MP_CLI_PATH, "mp_cli")):
            with open(src, "rb") as rf, open(os.path.join(tmpdir, name), "wb") as wf:
                wf.write(rf.read())
        has_webapp = os.path.isfile(WEBAPP_PATH)
        if has_webapp:
            with open(WEBAPP_PATH, "rb") as rf, open(os.path.join(tmpdir, "webapp_index.html"), "wb") as wf:
                wf.write(rf.read())
        with open(os.path.join(tmpdir, "demo_book.txt"), "w", encoding="utf-8") as bf:
            bf.write(SAMPLE_BOOK)

        httpd, http_port = start_http_server(tmpdir)
        print(f"Serving files on http://{lan_ip}:{http_port}/")

        try:
            dl_cmd1 = (
                "mkdir -p /var/upgrade/webapp /mnt/udisk/books /mnt/udisk/videos /mnt/udisk/photos /mnt/udisk/music /mnt/udisk/tts_cache /mnt/card && "
                f"wget -O /var/upgrade/zhiban_ui.tmp http://{lan_ip}:{http_port}/zhiban_ui && "
                f"wget -O /var/upgrade/mp_cli.tmp http://{lan_ip}:{http_port}/mp_cli"
                + (f" && wget -O /var/upgrade/webapp/index.html.tmp http://{lan_ip}:{http_port}/webapp_index.html" if has_webapp else "")
            )
            dl_cmd2 = (
                "mv -f /var/upgrade/zhiban_ui.tmp /var/upgrade/zhiban_ui && "
                "mv -f /var/upgrade/mp_cli.tmp /var/upgrade/mp_cli && "
                + ("mv -f /var/upgrade/webapp/index.html.tmp /var/upgrade/webapp/index.html && " if has_webapp else "")
                + "chmod 755 /var/upgrade/zhiban_ui /var/upgrade/mp_cli"
            )
            dl_cmd3 = (
                f"wget -O /mnt/udisk/books/shanhaijing.txt http://{lan_ip}:{http_port}/demo_book.txt && "
                f"printf 'STUDIO_URL=http://{lan_ip}:3001\\n' > /mnt/udisk/studio.conf"
            )
            print("=== 1. Downloading binaries & sample ebook to robot ===")
            res1 = telnet_run(ROBOT_IP, TELNET_PORT, dl_cmd1, timeout=20)
            print(res1)
            res2 = telnet_run(ROBOT_IP, TELNET_PORT, dl_cmd2, timeout=20)
            print(res2)
            res3 = telnet_run(ROBOT_IP, TELNET_PORT, dl_cmd3, timeout=20)
            print(res3)
            if "__ZB_CMD_DONE__:0" not in res1 or "__ZB_CMD_DONE__:0" not in res2:
                print("ERROR: download failed")
                sys.exit(1)
        finally:
            httpd.shutdown()

    print("=== 2. Creating /var/upgrade/run_ui.sh and /var/upgrade/boot_ui.sh ===")
    scripts_cmd = (
        "cat << 'EOF' > /var/upgrade/run_ui.sh\n"
        "#!/bin/sh\n"
        "killall mp_cli zhiban_ui 2>/dev/null\n"
        "echo 0 > /sys/class/backlight/owl_backlight/bl_power 2>/dev/null\n"
        "echo 500 > /sys/class/backlight/owl_backlight/brightness 2>/dev/null\n"
        "/var/upgrade/zhiban_ui > /tmp/zhiban_ui.log 2>&1\n"
        "killall mp_cli 2>/dev/null\n"
        "/var/upgrade/mp_cli resume_launcher 2>/dev/null\n"
        "EOF\n"
        "chmod 755 /var/upgrade/run_ui.sh\n"
        "cat << 'EOF' > /var/upgrade/boot_ui.sh\n"
        "#!/bin/sh\n"
        "i=0\n"
        "while [ $i -lt 30 ]; do\n"
        "    if grep -q 'goodix-ts' /proc/bus/input/devices 2>/dev/null && [ -n \"$(pidof launcher)\" ]; then\n"
        "        break\n"
        "    fi\n"
        "    sleep 1\n"
        "    i=$((i + 1))\n"
        "done\n"
        "sleep 3\n"
        "exec /var/upgrade/run_ui.sh\n"
        "EOF\n"
        "chmod 755 /var/upgrade/boot_ui.sh"
    )
    print(telnet_run(ROBOT_IP, TELNET_PORT, scripts_cmd, timeout=10))

    print("=== 3. Configuring autostart & disabling boot_watchdog fallback ===")
    autostart_cmd = (
        "touch /var/upgrade/.boot_alive_marker; echo 0 > /var/upgrade/.boot_crash_count; "
        "printf '#!/bin/sh\\ntouch /var/upgrade/.boot_alive_marker 2>/dev/null\\nexit 0\\n' > /var/upgrade/boot_watchdog.sh; "
        "chmod 755 /var/upgrade/boot_watchdog.sh; "
        "if ! grep -q 'boot_ui.sh' /var/upgrade/test.sh 2>/dev/null; then "
        "printf '\\n# 自定义桌面开机自启\\nif [ -x /var/upgrade/boot_ui.sh ]; then\\n    /var/upgrade/boot_ui.sh </dev/null >/dev/null 2>&1 &\\nfi\\n' >> /var/upgrade/test.sh; "
        "fi; sync; cat /var/upgrade/test.sh"
    )
    print(telnet_run(ROBOT_IP, TELNET_PORT, autostart_cmd, timeout=10))

    print("=== 4. Running self-test (--test) & mp_cli vol ===")
    res_test = telnet_run(ROBOT_IP, TELNET_PORT, "/var/upgrade/zhiban_ui --test && /var/upgrade/mp_cli vol", timeout=15)
    print(res_test)
    if "SELF_TEST: PASS" not in res_test:
        print("ERROR: self-test failed on device!")
        sys.exit(2)

    print("=== 5. Triggering clean reboot so zhiban_ui starts safely via boot_ui.sh ===")
    telnet_run(ROBOT_IP, TELNET_PORT, "sync && reboot", timeout=8)


if __name__ == "__main__":
    main()
