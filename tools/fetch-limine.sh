#!/bin/sh
# Fetch the Limine bootloader pieces this kernel links against.
# Keeps binary blobs out of the repo: everything here is downloaded, not committed.
set -e
VER="${LIMINE_VERSION:-12.12.0}"
DEST="$(dirname "$0")/../boot/limine"
ROOT="$(dirname "$0")/.."
mkdir -p "$DEST"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT

echo "fetching limine $VER"
curl -sL -o "$TMP/bin.tar.gz"  "https://github.com/Limine-Bootloader/Limine/releases/download/v$VER/limine-binary.tar.gz"
curl -sL -o "$TMP/src.tar.gz"  "https://github.com/Limine-Bootloader/Limine/releases/download/v$VER/limine-$VER.tar.gz"
tar xzf "$TMP/bin.tar.gz" -C "$TMP"
tar xzf "$TMP/src.tar.gz" -C "$TMP" "limine-$VER/limine-protocol/include/limine.h"

cp "$TMP"/limine-binary/limine-bios.sys     "$DEST/"
cp "$TMP"/limine-binary/limine-bios-cd.bin  "$DEST/"
cp "$TMP"/limine-binary/limine-uefi-cd.bin  "$DEST/"
cp "$TMP"/limine-binary/BOOTX64.EFI         "$DEST/"
cp "$TMP"/limine-binary/limine.c            "$DEST/"
cp "$TMP"/limine-binary/limine-bios-hdd.h   "$DEST/"
cp "$TMP/limine-$VER/limine-protocol/include/limine.h" "$ROOT/limine.h"

cc -std=c99 -D_FILE_OFFSET_BITS=64 -O2 "$DEST/limine.c" -o "$DEST/limine"
echo "ok: $DEST"
