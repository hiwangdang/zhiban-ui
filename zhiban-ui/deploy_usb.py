#!/usr/bin/env python3
"""
USB deploy for zhiban_ui -> Zhiban 1X, using adb only (no telnet needed).

Robot has to be plugged in over a USB data cable first.

  python3 deploy_usb.py --diag     # 只看状态：进程、test.sh、日志、挂载
  python3 deploy_usb.py            # 部署 + 自检 + 启动
  python3 deploy_usb.py --serial 1234abcd
"""

import os
import subprocess
import sys
import tempfile
import time

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
BINARY_PATH = os.path.join(BASE_DIR, "build", "zhiban_ui")
MP_CLI_PATH = os.path.join(BASE_DIR, "build", "mp_cli")
WEBAPP_PATH = os.path.abspath(os.path.join(BASE_DIR, "..", "zhiban-app", "www", "index.html"))
UPGRADE = "/var/upgrade"

RUN_UI = """#!/bin/sh
# 自定义桌面启动脚本（由 deploy_usb.py 生成）
# 注意：绝对不能 STOP 原厂 launcher。它参与硬件看门狗的喂狗，
# 被暂停约 60 秒后 owl_wdt 会直接复位整机（实测连续重启循环）。
killall mp_cli zhiban_ui 2>/dev/null
echo 0 > /sys/class/backlight/owl_backlight/bl_power 2>/dev/null
echo 500 > /sys/class/backlight/owl_backlight/brightness 2>/dev/null
# 不碰原厂 launcher：它负责喂硬件看门狗，杀掉或暂停都会导致整机复位/黑屏
/var/upgrade/zhiban_ui > /tmp/zhiban_ui.log 2>&1
killall mp_cli 2>/dev/null
"""

BOOT_UI = """#!/bin/sh
# 开机等待触摸屏与 launcher 就绪后接管桌面
i=0
while [ $i -lt 30 ]; do
    if grep -q 'goodix-ts' /proc/bus/input/devices 2>/dev/null && [ -n "$(pidof launcher)" ]; then
        break
    fi
    sleep 1
    i=$((i + 1))
done
sleep 3
# 反了也照跑，避免因为没有 launcher 就永远停在原厂桌面
exec /var/upgrade/run_ui.sh
"""

TEST_SH_TAIL = """
# 自定义桌面开机自启（deploy_usb.py）
if [ -x /var/upgrade/boot_ui.sh ]; then
    /var/upgrade/boot_ui.sh </dev/null >/dev/null 2>&1 &
fi
"""


def adb(args, serial=None, timeout=30):
    cmd = ["adb"]
    if serial:
        cmd += ["-s", serial]
    cmd += args
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=timeout)
    return r.returncode, (r.stdout or "") + (r.stderr or "")


def adb_shell(cmd, serial=None, timeout=30):
    return adb(["shell", cmd], serial=serial, timeout=timeout)


def pick_device():
    code, out = adb(["devices"])
    if code != 0:
        print("[x] adb 不可用：", out.strip())
        sys.exit(1)
    devices = []
    for line in out.splitlines()[1:]:
        parts = line.split()
        if len(parts) >= 2 and parts[1] == "device":
            devices.append(parts[0])
    if not devices:
        print("[x] 没有找到设备。请确认：")
        print("    1. 用的是能传数据的 USB 线（不是只充电的线）")
        print("    2. 机器人已经开机，并且插在电脑上")
        print("    3. 需要时先装好 Android platform-tools")
        sys.exit(1)
    if len(devices) > 1:
        print("[!] 发现多个设备，使用第一个：", devices[0])
    return devices[0]


def diag(serial):
    cmds = [
        ("进程", "ps | grep -E '[z]hiban_ui|[l]auncher|[x]webd|[s]air'"),
        ("pidof", "echo ui=$(pidof zhiban_ui) launcher=$(pidof launcher) xwebd=$(pidof xwebd) sair=$(pidof sair)"),
        ("test.sh", "cat /var/upgrade/test.sh 2>/dev/null"),
        ("升级目录", "ls -l /var/upgrade"),
        ("挂载", "mount | grep -E 'var|udisk|nand|ubi' "),
        ("运行日志", "cat /tmp/zhiban_ui.log 2>/dev/null | tail -40"),
        ("二进制自检", "/var/upgrade/zhiban_ui --test 2>&1 | tail -15"),
    ]
    for title, cmd in cmds:
        code, out = adb_shell(cmd, serial=serial)
        print(f"\n===== {title} =====\n{out.strip()}")


def disable_boot_watchdog(serial):
    """把面板自带的短命启动看门狗关掉，避免三次短路后回退原厂并清掉 test.sh。"""
    cmds = [
        "touch /var/upgrade/.boot_alive_marker",
        "echo 0 > /var/upgrade/.boot_crash_count",
        "echo disabled-by-deploy-usb > /var/upgrade/.watchdog_triggered",
        "printf '#!/bin/sh\\n# 已由 deploy_usb.py 停用\\ntouch /var/upgrade/.boot_alive_marker 2>/dev/null\\nexit 0\\n' > /var/upgrade/boot_watchdog.sh",
        "chmod 755 /var/upgrade/boot_watchdog.sh",
    ]
    for c in cmds:
        adb_shell(c, serial=serial)
    print("  开机看门狗回退: 已停用")


def ensure_test_sh(serial):
    """在 test.sh 里补齐 telnetd / xwebd / 自定义桌面自启，缺哪个补哪个。"""
    code, cur = adb_shell("cat /var/upgrade/test.sh 2>/dev/null", serial=serial)
    text = cur if code == 0 else ""
    need_telnet = "telnetd" not in text
    need_ui = "boot_ui.sh" not in text

    if not text.strip():
        body = "#!/bin/sh\n\nbusybox telnetd -p 23 -l /bin/sh\n"
        if os.path.exists(os.path.join(UPGRADE, "xwebd")) or True:
            body += "\nif [ -x /var/upgrade/xwebd ]; then\n    cd /var/upgrade && ./xwebd -d\nfi\n"
        body += TEST_SH_TAIL
        with tempfile.NamedTemporaryFile("w", suffix=".sh", delete=False) as f:
            f.write(body)
            tmp = f.name
        adb(["push", tmp, "/var/upgrade/test.sh"], serial=serial)
        os.unlink(tmp)
        print("[+] 重新生成 test.sh")
        return

    changed = False
    if need_telnet:
        text = "busybox telnetd -p 23 -l /bin/sh\n" + text
        changed = True
    if need_ui:
        text = text + TEST_SH_TAIL
        changed = True
    if changed:
        with tempfile.NamedTemporaryFile("w", suffix=".sh", delete=False) as f:
            f.write(text)
            tmp = f.name
        adb(["push", tmp, "/var/upgrade/test.sh"], serial=serial)
        os.unlink(tmp)
        print("[+] test.sh 已补充：", ("telnetd " if need_telnet else "") + ("自定义桌面自启" if need_ui else ""))
    adb_shell("chmod 755 /var/upgrade/test.sh", serial=serial)


def deploy(serial):
    for p in (BINARY_PATH, MP_CLI_PATH):
        if not os.path.isfile(p):
            print("[x] 缺少二进制：", p)
            sys.exit(1)

    print("=== 1. 上传二进制 ===")
    adb_shell("killall mp_cli zhiban_ui 2>/dev/null; sleep 1; mkdir -p /var/upgrade", serial=serial)
    for src, name in ((BINARY_PATH, "zhiban_ui"), (MP_CLI_PATH, "mp_cli")):
        code, out = adb(["push", src, f"{UPGRADE}/{name}.tmp"], serial=serial, timeout=120)
        print(f"  {name}: {'ok' if code == 0 else out.strip()}")
    adb_shell(f"mv -f {UPGRADE}/zhiban_ui.tmp {UPGRADE}/zhiban_ui; "
              f"mv -f {UPGRADE}/mp_cli.tmp {UPGRADE}/mp_cli; "
              f"chmod 755 {UPGRADE}/zhiban_ui {UPGRADE}/mp_cli", serial=serial)
    if os.path.isfile(WEBAPP_PATH):
        adb_shell(f"mkdir -p {UPGRADE}/webapp", serial=serial)
        code, out = adb(["push", WEBAPP_PATH, f"{UPGRADE}/webapp/index.html"], serial=serial, timeout=30)
        print(f"  webapp/index.html: {'ok' if code == 0 else out.strip()}")

    print("=== 2. 写启动脚本 ===")
    with tempfile.TemporaryDirectory() as td:
        for name, body in (("run_ui.sh", RUN_UI), ("boot_ui.sh", BOOT_UI)):
            p = os.path.join(td, name)
            with open(p, "w") as f:
                f.write(body)
            adb(["push", p, f"{UPGRADE}/{name}"], serial=serial)
    adb_shell(f"chmod 755 {UPGRADE}/run_ui.sh {UPGRADE}/boot_ui.sh", serial=serial)

    print("=== 3. 开机自启 ===")
    ensure_test_sh(serial)
    disable_boot_watchdog(serial)

    print("=== 4. 二进制自检 ===")
    code, out = adb_shell(f"{UPGRADE}/zhiban_ui --test", serial=serial, timeout=30)
    print(out.strip())
    if "SELF_TEST: PASS" not in out:
        print("[x] 自检没通过，先不启动。日志见上。")
        sys.exit(2)

    print("=== 5. 启动 ===")
    adb_shell(f"( {UPGRADE}/run_ui.sh </dev/null >/dev/null 2>&1 & )", serial=serial)
    time.sleep(3)
    _, alive = adb_shell("pidof zhiban_ui", serial=serial)
    if not alive.strip():
        # 从 adb shell 里起前台进程容易被 SIGHUP 带走，改用 nohup 再试一次
        adb_shell(f"killall zhiban_ui 2>/dev/null; "
                  f"nohup {UPGRADE}/run_ui.sh </dev/null >/dev/null 2>&1 &", serial=serial)
        time.sleep(3)

    print("=== 6. 检查 ===")
    _, out = adb_shell("echo 'ui='$(pidof zhiban_ui)' launcher='$(pidof launcher); "
                       "echo '--- log ---'; tail -20 /tmp/zhiban_ui.log 2>/dev/null", serial=serial)
    print(out.strip())


def main():
    args = sys.argv[1:]
    serial = None
    if "--serial" in args:
        serial = args[args.index("--serial") + 1]
    if "--diag" in args:
        diag(serial or pick_device())
        return
    deploy(serial or pick_device())


if __name__ == "__main__":
    main()
