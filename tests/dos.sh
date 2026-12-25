#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run small LE programs, each of which exits with 42 when what it checks holds: CF carried into a separate
# lifted entry (jump, fallthrough), and what Duke Nukem 3D needed (docs/duke-nukem-3d.md; the table below says each).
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

# Assembled with GNU as at 0x110000, where the object is loaded; each ends `mov eax, 4C2Ah; int 21h`, or 4C01h.
programs = {
    # cli, pushfd: IF is clear in what is pushed; sti, pushfd, cli, popfd: IF is set again
    "flags": "fa9c58f6c4027512fb9cfa9d9c58f6c4027407b82a4c0000cd21b8014c0000cd21",
    # a stack of its own on a selector whose base is not 0 (DPMI 0000h, 0007h, 0008h): mov ss, mov esp, a push into it,
    # and the first stack again
    "stack": "31c0b901000000cd31724e89c3b911000000ba00080000b807000000cd317239b900000000baffff0000b808000000cd31668cd2"
             "89e68ed3bc000400006867452301813dfc0b1100674523018ed289f47507b82a4c0000cd21b8014c0000cd21",
    # VBE: mode 103h with the linear buffer is set, and is the mode then; 155h is refused
    "vbe": "b8024f0000bb03410000cd106683f84f7527b8034f0000cd106681fb03417519b8024f0000bb55410000cd106683f84f7407"
           "b82a4c0000cd21b8014c0000cd21",
    # shl dl, 4; xor eax, eax; mov al, dl; add eax, row; jmp eax: the fourth of a row of stubs, 16 bytes each, which
    # jump back into the routine, padded with xchg ebx, ebx as Build's are
    "stubs": "eb1383f9047507b82a4c0000cd21b8014c0000cd21ba03000000c0e20431c088d00530001100ffe02e8db42600000000b9010000"
             "00ebcb87db87db87db87db90b902000000ebbb87db87db87db87db90b903000000ebab87db87db87db87db90b904000000eb9b",
    # a routine's add becomes sub: a constant stored over the opcode at a fixed address
    "form": "e82400000083f8057518c6053200110029e81300000083f8fb7507b82a4c0000cd21b8014c0000cd2131c0b90500000089c201c8c3",
    # a file created with one byte, opened for reading and writing, read, written at that place, read again from its start
    "file": "ba8300110031c9b43ccd21726f0fb7d8b901000000b440cd21b43ecd21ba83001100b8023d0000cd2172510fb7d8ba8a001100b901000000b43fcd21ba84001100b440cd21723531c931d2b800420000cd21ba8a001100b904000000b43fcd216683f802751666813d8a0011005458750bb43ecd21b82a4c0000cd21b8014c0000cd2154582e4441540000000000",
}
for name, code in programs.items():
    code = bytes.fromhex(code)
    struct.pack_into("<I", image, header + 0x2C, len(code))
    (out / (name + ".exe")).write_bytes(image + code)

# mov eax, f+1; mov [eax], 42; call f; cmp eax, 42 ... f: mov eax, 100000. The first operand has a fixup, by which the
# lifter knows that the program writes f's immediate
field = bytes.fromhex("b824000000c7002a000000e81300000083f82a7507b82a4c0000cd21b8014c0000cd21b8a0860100c3")
fixed = bytearray(image)
struct.pack_into("<I", fixed, header + 0x2C, len(field))
struct.pack_into("<2I", fixed, header + 0xCC, 0, 7)
fixed[header + 0xD4:header + 0xDB] = bytes.fromhex("0700 0100 01 2400")   # a 32-bit offset, at 1, of object 1 + 24h
(out / "field.exe").write_bytes(fixed + field)

# The program bound to its extender, as DOS/4GW Professional's are: an MZ image of one page, a BW module, the program
stub = bytearray(0x200)
stub[:2] = b"MZ"
struct.pack_into("<2H", stub, 2, 0, 1)
module = bytearray(0x40)
module[:2] = b"BW"
struct.pack_into("<I", module, 0x1C, 0x240)
(out / "bound.exe").write_bytes(stub + module + (out / "flags.exe").read_bytes())
PY

one() {
  local method=$1 exe=$out/$1.exe status
  tools/build-app.sh "$exe" "$out/$method" > "$out/$method.log" 2>&1 || { tail -20 "$out/$method.log"; return 1; }
  # (so small a program's stubs are also lifted one by one, so that it would run without its jump resolved)
  [ "$method" != stubs ] || grep -q '^1 jump tables recovered; 0 indirect jumps left unresolved' "$out/$method.log" || { echo "stubs: the jump into the row was not resolved" >&2; return 1; }
  status=0
  SW_STRICT=1 SW_CLOCK=16667 timeout 30 node web/run-node.mjs "$out/$method/app.wasm" "$exe" || status=$?
  [ "$status" = 42 ] || { echo "$method: got exit $status, expected 42" >&2; return 1; }
}
for method in jump fallthrough flags stack vbe stubs form file field bound; do one $method; done
echo "DOS: 10 small programs: the carry flag into a lifted entry, IF, a stack of its own, VBE, code that is written over, a bound program"
