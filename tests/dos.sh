#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run small LE programs. Two must carry CF into a separate lifted entry. The third writes over its own code
# as the Build engine and Apogee's sound library do; it ends with 42, or with the number of the check that failed.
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

# The program below: bytes in hex, `name:` a label, `<name+n>` its address (with a fixup), `>name` a 32-bit distance.
source = '''
  bd01000000                          ; 1: a double shift's count is written (the engine's flat sprites)
  c605<count>08 b811000000 ba000000ab 0fa4d0 count: 04 3dab110000 0f85>fail
  bd02000000                          ; 2: a ModRM byte is written: mov ah,[edi] made mov al,[edi]
  bf<data> 31c0 c605<modrm+1>07 modrm: 8a27 83f85a 0f85>fail
  bd03000000                          ; 3: a field written through a register
  b978563412 b8<field> 8908 ba field: 00000000 81fa78563412 0f85>fail
  bd04000000                          ; 4: a jump to one of sixteen cases, 16 bytes apart, with no table
  b202 c0e204 31c0 8ac2 05<cases> ffe0 align: cases: CASES after: 80f902 0f85>fail
  bd05000000                          ; 5: pushfd and popfd keep the interrupt flag
  fb 9c fa 9d 9c 58 a900020000 0f84>fail fa 9c 58 a900020000 0f85>fail fb
  bd06000000                          ; 6: a stack in a selector with a base
  31c0 b901000000 cd31 89c6 89c3 b807000000 b911000000 ba00080000 cd31 b808000000 31c9 baff0f0000 cd31
  89e7 8cd1 8ed6 bc00010000 6867452301 8ed1 89fc 813d<stack+fc>67452301 0f85>fail
  bd2a000000 fail: 89e8 b44c cd21
  data: 5a
'''
cases = " ".join(f"b1{k:02x} e9>after align:" for k in range(16))
words = [w for line in source.splitlines() for w in line.split(";")[0].replace("CASES", cases).split()]
code, labels, refs = bytearray(), {"stack": 0x800}, []
for word in words:
    while word:
        if word == "align:":
            code += b"\x90" * (-len(code) % 16); break
        if word.endswith(":"):
            labels[word[:-1]] = len(code); break
        if word[0] == "<":
            name, word = word[1:].split(">", 1); refs.append((len(code), name, True)); code += bytes(4)
        elif word[0] == ">":
            refs.append((len(code), word[1:], False)); code += bytes(4); break
        else:
            code.append(int(word[:2], 16)); word = word[2:]
fixups = b""
for at, name, absolute in refs:
    name, _, add = name.partition("+")
    target = labels[name] + int(add or "0", 16)
    struct.pack_into("<i", code, at, 0 if absolute else target - at - 4)
    if absolute: fixups += struct.pack("<BBHBH", 7, 0, at, 1, target)
assert header + 0xD4 + len(fixups) <= data and len(code) <= 0x800
struct.pack_into("<II", image, header + 0xCC, 0, len(fixups))
image[header + 0xD4:header + 0xD4 + len(fixups)] = fixups
struct.pack_into("<I", image, header + 0x2C, len(code))
(out / "written.exe").write_bytes(image + code)
PY

for method in jump fallthrough written; do
  exe=$out/$method.exe
  tools/build-app.sh "$exe" "$out/$method"
  status=0
  SW_STRICT=1 SW_CLOCK=16667 timeout 30 node web/run-node.mjs "$out/$method/app.wasm" "$exe" || status=$?
  [ "$status" = 42 ] || { echo "$method: got exit $status, expected 42" >&2; exit 1; }
done
echo "DOS: carry flag survives a jump and fall-through into a lifted entry"
echo "DOS: written code (a count, a ModRM byte, a field through a register), spaced cases, popfd, a based stack"
