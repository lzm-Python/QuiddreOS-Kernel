#!/usr/bin/env python3
"""QK 0.2 第十四批：开机自举到 wm.qe。

第一次开机写 wm.boot 标志文件；第二次开机不换盘，看是不是 wm.qe 直接接管屏幕，
打 ls 看文件表，再 quit 回内核桌面。


第一次跑 fsw.qe 写 t1.txt，关机；第二次不换盘直接开，看表里有没有 t1.txt、
内容对不对。这才是"文件系统真的落盘了"，而不是只在内核内存里改表。

用法： python3 tools/smoke06.py
"""
import os, shutil, socket, subprocess, time, select

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "qk.iso")
IMG = os.path.join(ROOT, "build", "qfs.img")
OUT = os.path.join(ROOT, "build")
DISK = "/tmp/qk7-disk.img"
MON = "/tmp/qk7-mon.sock"
SER = os.path.join(OUT, "s6.log")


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


def key(k):
    mon("sendkey %s" % k, 0.10)


def typ(text):
    table = {" ": "spc", "-": "minus", "_": "shift-minus", ".": "dot", "/": "slash"}
    for ch in text:
        key(table.get(ch, ch))


def cmd(text, wait=1.2):
    typ(text)
    key("ret")
    time.sleep(wait)


def boot(tag):
    if os.path.exists(MON):
        os.unlink(MON)
    qemu = [
        "qemu-system-x86_64", "-M", "pc", "-m", "256M",
        "-cdrom", ISO,
        "-drive", "file=%s,format=raw,if=ide,index=0,file.locking=off" % DISK,
        "-serial", "file:" + SER,
        "-display", "none", "-vnc", ":9", "-no-reboot",
        "-monitor", "unix:%s,server,nowait" % MON,
    ]
    p = subprocess.Popen(qemu, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    time.sleep(7.5)
    print("[%s] up" % tag)
    return p


def down(p):
    try:
        mon("quit", 0.2)
    except Exception:
        pass
    time.sleep(0.6)
    if p.poll() is None:
        p.kill()


def main():
    if os.path.exists(SER):
        os.unlink(SER)
    shutil.copyfile(IMG, DISK)

    p = boot("boot1")
    try:
        cmd("write wm.boot 1", 2.0)
        shot("s7-1-flag.ppm")
    finally:
        down(p)

    p = boot("boot2")
    try:
        time.sleep(2.0)
        shot("s7-2-autowm.ppm")
        typ("ls")
        key("ret")
        time.sleep(1.5)
        shot("s7-3-autowm-ls.ppm")
        typ("quit")
        key("ret")
        time.sleep(3.0)
        shot("s7-4-back.ppm")
    finally:
        down(p)

    print("--- serial ---")
    if os.path.exists(SER):
        with open(SER, "r", errors="replace") as f:
            print(f.read()[-2500:])


if __name__ == "__main__":
    main()
