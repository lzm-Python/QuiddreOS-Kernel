#!/usr/bin/env python3
"""QK 0.2 batch-1 check: page tables, then IST double fault.

usage: python3 tools/smoke02.py [vmm|ist]
  vmm : boot, run `vmm`, then `probe` (identity map must be gone)
  ist : boot, run `ist`  (broken stack + int3 must land on IST, not reboot)

outputs build/s2-<mode>-*.ppm and build/s2-<mode>.log
"""
import os
import socket
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BUILD = os.path.join(ROOT, "build")
ISO = os.path.join(ROOT, "qk.iso")
MON = "/tmp/qk-monitor.sock"

mode = sys.argv[1] if len(sys.argv) > 1 else "vmm"
SERIAL = os.path.join(BUILD, "s2-%s.log" % mode)


def mon(sock, cmd, wait=0.4):
    sock.sendall((cmd + "\n").encode())
    time.sleep(wait)
    try:
        return sock.recv(65536).decode(errors="replace")
    except socket.timeout:
        return ""


def type_text(sock, text):
    for ch in text:
        key = {" ": "spc", "-": "minus", ".": "dot", "/": "slash"}.get(ch, ch)
        mon(sock, "sendkey " + key, wait=0.05)
    mon(sock, "sendkey ret", wait=0.3)


def shot(sock, name):
    path = os.path.join(BUILD, name)
    mon(sock, "screendump " + path, wait=1.2)
    return path


def main():
    os.makedirs(BUILD, exist_ok=True)
    for p in (MON, SERIAL):
        if os.path.exists(p):
            os.unlink(p)

    cmd = [
        "qemu-system-x86_64", "-M", "q35", "-m", "256M",
        "-cdrom", ISO,
        "-serial", "file:" + SERIAL,
        "-display", "none",
        "-monitor", "unix:%s,server,nowait" % MON,
        "-no-reboot",
    ]
    proc = subprocess.Popen(cmd, stdout=subprocess.DEVNULL, stderr=subprocess.STDOUT)
    try:
        deadline = time.time() + 15
        sock = None
        while time.time() < deadline:
            try:
                sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                sock.connect(MON)
                sock.settimeout(1.0)
                break
            except OSError:
                time.sleep(0.2)
        if sock is None:
            print("monitor socket never came up")
            return 1

        mon(sock, "", 0.5)
        time.sleep(4.0)
        print("shot:", shot(sock, "s2-%s-1-boot.ppm" % mode))

        if mode == "vmm":
            type_text(sock, "vmm")
            time.sleep(1.0)
            print("shot:", shot(sock, "s2-%s-2-vmm.ppm" % mode))
            type_text(sock, "probe")
            time.sleep(1.5)
            print("shot:", shot(sock, "s2-%s-3-probe.ppm" % mode))
        else:
            type_text(sock, "ist")
            time.sleep(2.0)
            print("shot:", shot(sock, "s2-%s-2-ist.ppm" % mode))
            time.sleep(6.0)  # if it triple faulted, the box would be gone by now
            print("still alive:", proc.poll() is None)

        mon(sock, "quit", 0.5)
    finally:
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode(errors="replace")
    print("=== serial (tail) ===")
    print("\n".join(data.splitlines()[-30:]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
