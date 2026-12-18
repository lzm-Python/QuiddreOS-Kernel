#!/usr/bin/env python3
"""QK 0.2 第三批冒烟测试：桌面、鼠标、控制台命令、抢占式调度。

用法： python3 tools/smoke04.py [steps]
   steps = gui（默认）| console | mouse | all
"""
import os, socket, subprocess, sys, time, select

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "qk.iso")
OUT = os.path.join(ROOT, "build")
MON = "/tmp/qk-mon.sock"
SER = os.path.join(OUT, "s4.log")


def mon(cmd, wait=0.35):
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.connect(MON)
    s.settimeout(2.0)
    s.recv(8192)
    s.sendall((cmd + "\n").encode())
    time.sleep(wait)
    buf = b""
    try:
        while True:
            r, _, _ = select.select([s], [], [], 0.2)
            if not r:
                break
            chunk = s.recv(8192)
            if not chunk:
                break
            buf += chunk
    except socket.timeout:
        pass
    s.close()
    return buf.decode(errors="replace")


def shot(name):
    p = os.path.join(OUT, name)
    mon("screendump %s" % p, 0.8)
    print("shot ->", p, os.path.getsize(p) if os.path.exists(p) else "MISSING")
    return p


def key(k):
    mon("sendkey %s" % k, 0.12)


def typ(text):
    table = {" ": "spc", "-": "minus", "_": "shift-minus", ".": "dot", "/": "slash"}
    for ch in text:
        key(table.get(ch, ch))


def main():
    steps = sys.argv[1] if len(sys.argv) > 1 else "gui"
    if os.path.exists(MON):
        os.unlink(MON)
    os.makedirs(OUT, exist_ok=True)
    if os.path.exists(SER):
        os.unlink(SER)

    qemu = [
        "qemu-system-x86_64", "-M", "q35", "-m", "256M",
        "-cdrom", ISO, "-serial", "file:" + SER,
        "-display", "none", "-vnc", ":9", "-no-reboot",
        "-monitor", "unix:%s,server,nowait" % MON,
    ]
    proc = subprocess.Popen(qemu, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(7.0)
        shot("s4-1-desktop.ppm")

        if steps in ("console", "all"):
            typ("help")
            key("ret")
            time.sleep(1.2)
            shot("s4-2-help.ppm")
            typ("user")
            key("ret")
            time.sleep(2.5)
            shot("s4-3-user.ppm")
            typ("spin")
            key("ret")
            time.sleep(2.0)
            typ("tasks")
            key("ret")
            time.sleep(1.5)
            shot("s4-4-tasks.ppm")

        if steps in ("mouse", "all"):
            for _ in range(18):
                mon("mouse_move 12 -8", 0.05)
            time.sleep(0.5)
            shot("s4-5-mouse.ppm")

        time.sleep(1.0)
        print("serial tail:")
        if os.path.exists(SER):
            with open(SER, "r", errors="replace") as f:
                print(f.read()[-2000:])
    finally:
        try:
            mon("quit", 0.2)
        except Exception:
            pass
        time.sleep(0.5)
        if proc.poll() is None:
            proc.kill()


if __name__ == "__main__":
    main()
