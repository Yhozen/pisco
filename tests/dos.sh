#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run two small LE programs. Both must carry CF into a separate lifted entry.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
out=out/test-dos
mkdir -p "$out"
python3 - "$out" <<'PY'
from pathlib import Path
import struct
import sys

out = Path(sys.argv[1])
header = 0x40
data = 0x200
image = bytearray(data)
image[:2] = b"MZ"
struct.pack_into("<I", image, 0x3C, header)
image[header:header + 4] = b"LE\0\0"
struct.pack_into("<H", image, header + 8, 2)
for offset, value in {
    0x14: 1, 0x18: 1, 0x20: 1, 0x24: 0x1000, 0x28: 0x1000,
    0x40: 0xB0, 0x44: 1, 0x48: 0xC8, 0x68: 0xCC, 0x6C: 0xD4, 0x80: data,
}.items():
    struct.pack_into("<I", image, header + offset, value)
struct.pack_into("<6I", image, header + 0xB0, 0x1000, 0x10000, 7, 1, 1, 0)
image[header + 0xC8:header + 0xCC] = bytes((0, 0, 1, 0))

# JNC skips the exit on the first call. STC must make the next arrival exit with 42.
check_carry = bytes.fromhex("73 07 b8 2a 4c 00 00 cd 21 c3")
for name, entry in {
    "jump": bytes.fromhex("e8 1b 00 00 00 f9 eb 18").ljust(0x20, b"\0"),
    "fallthrough": bytes.fromhex("e8 01 00 00 00 f9"),
}.items():
    code = entry + check_carry
    struct.pack_into("<I", image, header + 0x2C, len(code))
    (out / (name + ".exe")).write_bytes(image + code)
PY

for method in jump fallthrough; do
  exe=$out/$method.exe
  tools/build-app.sh "$exe" "$out/$method"
  status=0
  SW_STRICT=1 SW_CLOCK=16667 timeout 30 node web/run-node.mjs "$out/$method/app.wasm" "$exe" || status=$?
  [ "$status" = 42 ] || { echo "$method: got exit $status, expected 42" >&2; exit 1; }
done
echo "DOS: carry flag survives a jump and fall-through into a lifted entry"
