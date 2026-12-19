#!/usr/bin/env python3
"""mkfs_qfs.py - build a QFS1 disk image that QK 0.2 reads.

Layout (must match kernel/qfs.c byte for byte):
  sector 0        superblock, 512 B
  sector 1..64    file table, 512 entries x 64 B
  sector 128..    file data, each file contiguous

entry (64 B):
  char name[40], u32 start_sector, u32 size, u32 flags (1=exec), u32 pad[3]
"""
import argparse
import os
import struct
import sys

SECTOR = 512
TABLE_SECTOR = 1
TABLE_SECTORS = 64
DATA_SECTOR = 128
MAX_FILES = 512
MAGIC = 0x31534651  # "QFS1"


def build(out_path, size_mb, files):
    if len(files) > MAX_FILES:
        sys.exit("too many files for a 512-entry table")
    total = size_mb * 1024 * 1024
    img = bytearray(total)

    entries = []
    cursor = DATA_SECTOR
    for name, path in files:
        with open(path, "rb") as f:
            data = f.read()
        need = (len(data) + SECTOR - 1) // SECTOR
        if cursor + need > total // SECTOR:
            sys.exit(f"image too small for {name} ({len(data)} bytes)")
        off = cursor * SECTOR
        img[off:off + len(data)] = data
        entries.append((name, cursor, len(data), 1))
        cursor += need

    sb = struct.pack("<8I", MAGIC, 1, SECTOR, len(entries),
                     TABLE_SECTOR, DATA_SECTOR, total // SECTOR, 0)
    img[0:len(sb)] = sb

    tbl = bytearray(TABLE_SECTORS * SECTOR)
    for i, (name, start, size, flags) in enumerate(entries):
        raw = name.encode()[:39]
        rec = raw + b"\0" * (40 - len(raw))
        rec += struct.pack("<4I", start, size, flags, 0) + b"\0" * 8
        tbl[i * 64:(i + 1) * 64] = rec
    base = TABLE_SECTOR * SECTOR
    img[base:base + len(tbl)] = tbl

    with open(out_path, "wb") as f:
        f.write(img)
    used = sum(e[2] for e in entries)
    print(f"qfs: {out_path} {len(img)} B, {len(entries)} files, {used} B data, "
          f"{cursor} sectors used of {total // SECTOR}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="build/qfs.img")
    ap.add_argument("--size-mb", type=int, default=16)
    ap.add_argument("--dir", default="build/usr", help="add every *.qe in this dir")
    ap.add_argument("--add", action="append", default=[],
                    help="name:path[:exec] extra files")
    args = ap.parse_args()

    files = []
    if args.dir and os.path.isdir(args.dir):
        for n in sorted(os.listdir(args.dir)):
            if n.endswith(".qe"):
                files.append((n, os.path.join(args.dir, n)))
    for spec in args.add:
        parts = spec.split(":")
        if len(parts) < 2:
            sys.exit(f"bad --add spec: {spec}")
        files.append((parts[0], parts[1]))
    if not files:
        sys.exit("no input files")
    os.makedirs(os.path.dirname(args.out) or ".", exist_ok=True)
    build(args.out, args.size_mb, files)


if __name__ == "__main__":
    main()
