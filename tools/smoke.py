#!/usr/bin/env python3
"""QK boot smoke test: boot the ISO, screenshot the framebuffer, type into the
guest through the PS/2 controller, and capture both screen and serial.

usage: python3 tools/smoke.py
outputs: build/shot-boot.ppm, build/shot-info.ppm, build/shot-fault.ppm, build/serial.log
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
SERIAL = os.path.join(BUILD, "serial.log")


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
    mon(sock, "screendump " + path, wait=1.0)
    return path


def main():
    os.makedirs(BUILD, exist_ok=True)
    if os.path.exists(MON):
        os.unlink(MON)
    if os.path.exists(SERIAL):
        os.unlink(SERIAL)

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
        print("shot:", shot(sock, "shot-boot.ppm"))

        type_text(sock, "info")
        time.sleep(1.0)
        print("shot:", shot(sock, "shot-info.ppm"))

        type_text(sock, "help")
        time.sleep(0.8)

        type_text(sock, "fault")
        time.sleep(1.5)
        print("shot:", shot(sock, "shot-fault.ppm"))

        mon(sock, "quit", 0.5)
    finally:
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()

    with open(SERIAL, "rb") as f:
        data = f.read().decode(errors="replace")
    print("=== serial (tail) ===")
    print("\n".join(data.splitlines()[-24:]))
    return 0


if __name__ == "__main__":
    sys.exit(main())
