#!/usr/bin/env python3
"""QK 0.2 第十六批冒烟：内核没有界面，一切都在 wm.qe 里

开机 -> 内核拉起 fsd/kbdsvc/moused/wm -> 直接在 wm 的终端里敲命令。
键盘走 kbdsvc.qe（ring3），鼠标走 moused.qe（ring3），内核不认字符也不解包。
"""
import os, socket, subprocess, sys, time, shutil

ROOT = "/home/user/quiddre-kernel"
ISO = os.path.join(ROOT, "qk.iso")
IMG = os.path.join(ROOT, "build", "qfs.img")
DISK = "/tmp/qk8-disk.img"
MON = "/tmp/qk8-mon.sock"
OUT = os.path.join(ROOT, "build")
SER = os.path.join(OUT, "s8.log")

def mon(cmd, wait=0.3):
    s = socket.socket(socket.AF_UNIX)
    s.settimeout(3)
    s.connect(MON)
    time.sleep(0.15)
    try:
        s.recv(65536)
    except Exception:
        pass
    s.sendall((cmd + "\n").encode())
    time.sleep(wait)
    try:
        s.recv(65536)
    except Exception:
        pass
    s.close()

KEYMAP = {" ": "spc", ".": "dot", "-": "minus", "/": "slash", "_": "shift-minus"}

def key(ch):
    mon("sendkey " + KEYMAP.get(ch, ch), 0.05)

def typ(text, wait=0.6):
    for ch in text:
        key(ch)
    mon("sendkey ret", wait)

def shot(name):
    p = os.path.join(OUT, name)
    mon("screendump " + p, 1.2)
    print("shot ->", p, os.path.getsize(p) if os.path.exists(p) else "MISSING")

def main():
    for f in (MON,):
        if os.path.exists(f):
            os.unlink(f)
    if os.path.exists(SER):
        os.unlink(SER)
    shutil.copyfile(IMG, DISK)
    qemu = ["qemu-system-x86_64", "-M", "pc", "-m", "256M",
            "-cdrom", ISO,
            "-drive", "file=%s,format=raw,if=ide,index=0,file.locking=off" % DISK,
            "-serial", "file:" + SER,
            "-display", "none", "-vnc", ":9", "-no-reboot",
            "-monitor", "unix:%s,server,nowait" % MON]
    proc = subprocess.Popen(qemu, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(9)
        shot("s8-1-wm.ppm")
        typ("ls")
        shot("s8-2-ls.ppm")
        typ("cat readme.txt")
        shot("s8-3-cat.ppm")
        typ("write t9.txt hello from wm")
        typ("cat t9.txt")
        shot("s8-4-write.ppm")
        typ("ls")
        shot("s8-4b-ls.ppm")
        typ("run hi.qe", 2.0)
        shot("s8-5-run.ppm")
        typ("tasks")
        shot("s8-6-tasks.ppm")
        typ("disk")
        shot("s8-7-disk.ppm")
        mon("mouse_move 120 -40", 0.2)
        mon("mouse_move 120 -40", 0.4)
        mon("mouse_button 1", 0.5)
        for _ in range(4):
            mon("mouse_move -30 22", 0.1)
        shot("s8-8-drag.ppm")
        mon("mouse_button 0", 0.3)
        typ("quit", 4.0)
        shot("s8-9-again.ppm")
    finally:
        try:
            mon("quit", 0.2)
        except Exception:
            pass
        time.sleep(0.4)
        if proc.poll() is None:
            proc.kill()
    print("--- serial tail ---")
    if os.path.exists(SER):
        with open(SER, "r", errors="replace") as f:
            print(f.read()[-2500:])

if __name__ == "__main__":
    main()
