#!/usr/bin/env python3
"""QK 0.2 第四批冒烟：ata 盘 + qfs + ELF 加载 + ring3 抢占。

用法： python3 tools/smoke05.py [fs|preempt|all]
"""
import os, shutil, socket, subprocess, sys, time, select

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
ISO = os.path.join(ROOT, "qk.iso")
IMG = os.path.join(ROOT, "build", "qfs.img")
OUT = os.path.join(ROOT, "build")
DISK = "/tmp/qk5-disk.img"
MON = "/tmp/qk5-mon.sock"
SER = os.path.join(OUT, "s5.log")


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
    mon("sendkey %s" % k, 0.10)


def typ(text):
    table = {" ": "spc", "-": "minus", "_": "shift-minus", ".": "dot", "/": "slash"}
    for ch in text:
        key(table.get(ch, ch))


def cmd(text, wait=1.2):
    typ(text)
    key("ret")
    time.sleep(wait)


def main():
    steps = sys.argv[1] if len(sys.argv) > 1 else "all"
    if os.path.exists(MON):
        os.unlink(MON)
    os.makedirs(OUT, exist_ok=True)
    if os.path.exists(SER):
        os.unlink(SER)
    shutil.copyfile(IMG, DISK)

    qemu = [
        "qemu-system-x86_64", "-M", "pc", "-m", "256M",
        "-cdrom", ISO,
        "-drive", "file=%s,format=raw,if=ide,index=0,file.locking=off" % DISK,
        "-serial", "file:" + SER,
        "-display", "none", "-vnc", ":9", "-no-reboot",
        "-monitor", "unix:%s,server,nowait" % MON,
    ]
    proc = subprocess.Popen(qemu, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        time.sleep(7.5)
        shot("s5-1-desktop.ppm")

        if steps in ("fs", "all"):
            cmd("disk", 0.8)
            shot("s5-2-disk.ppm")
            cmd("ls", 0.8)
            shot("s5-3-ls.ppm")
            cmd("cat readme.txt", 1.0)
            shot("s5-4-cat.ppm")
            cmd("run hello.qe", 2.5)
            shot("s5-5-run.ppm")
            cmd("tasks", 1.0)
            shot("s5-6-tasks.ppm")

        if steps in ("demand", "all"):
            cmd("dmesg", 0.8) if False else None
            cmd("run fault.qe", 2.5)
            shot("s5-10-fault.ppm")
            cmd("tasks", 1.0)
            shot("s5-11-fault-tasks.ppm")

        if steps in ("fsw", "all"):
            cmd("run fsw.qe", 4.0)
            shot("s5-12-fsw.ppm")
            cmd("ls", 1.0)
            shot("s5-13-fsw-ls.ppm")
            cmd("cat t1.txt", 1.2)
            shot("s5-14-fsw-cat.ppm")

        if steps in ("guiwrite", "all"):
            cmd("write t2.txt hello from the qk console", 1.2)
            shot("s5-15-write.ppm")
            cmd("ls", 1.0)
            shot("s5-16-write-ls.ppm")
            cmd("cat t2.txt", 1.2)
            shot("s5-17-write-cat.ppm")


        if steps in ("ipc", "all"):
            cmd("run ipc.qe", 4.0)
            shot("s5-19-ipc.ppm")
            cmd("tasks", 1.0)
            shot("s5-20-ipc-tasks.ppm")

        if steps in ("kbd", "all"):
            cmd("run kbtest.qe", 1.5)
            for ch in "abc":
                key(ch)
                time.sleep(0.25)
            time.sleep(0.6)
            shot("s5-21-kbd.ppm")
            key("q")
            time.sleep(1.2)
            shot("s5-22-kbd-out.ppm")

        if steps in ("block", "all"):
            cmd("run block.qe", 2.0)
            cmd("tasks", 1.2)
            shot("s5-23-block.ppm")

        if steps in ("svc", "all"):
            cmd("svc kbdsvc.qe", 2.5)
            for ch in "ab":
                key(ch)
                time.sleep(0.3)
            time.sleep(0.8)
            shot("s5-24-svc.ppm")
            key("q")
            time.sleep(1.2)
            cmd("ls", 1.0)
            shot("s5-25-svc-q.ppm")

        if steps in ("wm", "all"):
            cmd("wm", 3.5)
            shot("s5-30-wm.ppm")
            mon("mouse_move 120 -60", 0.2)
            mon("mouse_move 120 -60", 0.2)
            mon("mouse_move 191 -142", 0.4)
            mon("mouse_move 0 -43", 1.0)
            mon("mouse_button 1", 0.9)
            for i in range(6):
                mon("mouse_move -22 18", 0.10)
            shot("s5-31b-drag.ppm")
            mon("mouse_button 0", 0.3)
            for ch in "help":
                key(ch)
            key("ret")
            time.sleep(1.0)
            shot("s5-31-wm.ppm")
            for ch in "ls":
                key(ch)
            key("ret")
            time.sleep(1.2)
            shot("s5-33-ls.ppm")
            for ch in "cat readme.txt":
                key({" ": "spc", ".": "dot", "-": "minus"}.get(ch, ch))
            key("ret")
            time.sleep(1.5)
            shot("s5-34-cat.ppm")
            for ch in "quit":
                key(ch)
            key("ret")
            time.sleep(3.0)
            shot("s5-32-wm-back.ppm")

        if steps in ("paint", "all"):
            cmd("run paint.qe", 2.5)
            shot("s5-28-paint.ppm")
            time.sleep(1.0)
            shot("s5-29-paint.ppm")

        if steps in ("mouse", "all"):
            cmd("ms moused.qe", 2.0)
            mon("mouse_move 40 24", 0.25)
            mon("mouse_move 40 24", 0.25)
            time.sleep(0.6)
            shot("s5-26-ms.ppm")
            mon("mouse_move -16 -8", 0.25)
            mon("mouse_move -16 -8", 0.25)
            time.sleep(1.2)
            shot("s5-27-ms.ppm")

        if steps in ("preempt", "all"):
            cmd("run spin.qe", 2.5)
            shot("s5-7-spin-run.ppm")
            cmd("tasks", 1.2)
            shot("s5-8-spin-tasks.ppm")
            for _ in range(10):
                mon("mouse_move 9 -6", 0.05)
            time.sleep(0.6)
            shot("s5-9-spin-mouse.ppm")

        # mkfs 会清掉整块盘，必须放在最后，否则后面的用例找不到文件
        if steps in ("wipe", "all"):
            cmd("mkfs", 1.5)
            cmd("ls", 1.0)
            shot("s5-18-mkfs.ppm")

        time.sleep(0.5)
        print("--- serial tail ---")
        if os.path.exists(SER):
            with open(SER, "r", errors="replace") as f:
                print(f.read()[-2500:])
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
