#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/atari800xl.sh: a 16 KB Atari 800XL cartridge of our own, made here, lifted and run on the Atari 800XL runtime
# in Node (no game files needed). The runtime's reset calls the cartridge's init and starts it (os.c); its code works
# out values whose bytes are known (decimal arithmetic, an indirect indexed load, a read-modify-write of the zero
# page, a table of return addresses) and stores them at $0600; after 60 frames (SW_TRACE=3) they must be there.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
out=out/test-atari800xl
mkdir -p "$out"
python3 -I - "$out/test.rom" <<'PY'
import sys

rom = bytearray(16384)
def put(a, code): rom[a - 0x8000:a - 0x8000 + len(code)] = code
def w(a): return bytes((a & 0xFF, a >> 8))
start, data, table, routine = 0xA000, 0xA100, 0xA180, 0xA200
code = bytes([
    0xF8, 0xA9, 0x19, 0x18, 0x69, 0x28, 0x8D, 0x00, 0x06,   # sed; lda #$19; clc; adc #$28; sta $0600 (decimal: $47)
    0xA9, 0x50, 0x38, 0xE9, 0x01, 0x8D, 0x01, 0x06, 0xD8,   # lda #$50; sec; sbc #$01; sta $0601 ($49); cld
    0xA9, data & 0xFF, 0x85, 0xF0, 0xA9, data >> 8, 0x85, 0xF1,   # the pointer at $f0
    0xA0, 0x03, 0xB1, 0xF0, 0x8D, 0x02, 0x06,               # ldy #3; lda ($f0),y; sta $0602 ($7f)
    0xA9, 0x0F, 0x85, 0xF2, 0x06, 0xF2, 0xA5, 0xF2, 0x8D, 0x03, 0x06,   # lda #$0f; sta $f2; asl $f2; lda $f2; sta $0603 ($1e)
    0xA0, 0x02, 0xB9]) + w(table + 1) + bytes([0x48, 0xB9]) + w(table) + bytes([0x48, 0x60])   # the second entry, by RTS
put(start, code)
back = start + len(code)
put(back, bytes([0x4C]) + w(back))                          # done: jmp *
put(table, w(0xA2F0 - 1) + w(routine - 1))
put(routine, bytes([0xA9, 0x42, 0x8D, 0x04, 0x06, 0x4C]) + w(back))   # lda #$42; sta $0604; jmp back
put(0xA2F0, bytes([0x60]))
put(data, bytes([1, 2, 3, 0x7F]))
put(0xA300, bytes([0x60]))                                  # init: rts
put(0xBFFA, w(start) + bytes([0x00, 0x04]) + w(0xA300))     # start, a cartridge, start it (no disk), init
put(0x9FFC, bytes([0xFF]))                                  # (no second, 8 KiB cartridge at $8000: the OS looks there too)
open(sys.argv[1], "wb").write(rom)
PY
BASE=atari-800xl tools/build-app.sh "$out/test.rom" "$out" > "$out/build.log" 2>&1 || { tail "$out/build.log"; exit 1; }
SW_TRACE=3 SW_MAX_FRAMES=60 SW_CLOCK=16667 timeout 60 node web/run-node.mjs "$out/app.wasm" "$out/test.rom" > "$out/run.log" 2>&1 || { grep -v ' ram ' "$out/run.log" | tail -5; exit 1; }
# (the RAM at the last frame's vertical blank)
got=$(grep -o 'ram [0-9]* [0-9a-f]*' "$out/run.log" | tail -1 | cut -d' ' -f3 | cut -c$((2 * 0x600 + 1))-$((2 * 0x605)))
want=47497f1e42   # $0600-$0604: $47, $49, $7f, $1e, $42
[ "$got" = "$want" ] || { echo "RAM \$0600-\$0604 after 60 frames: $got, not $want"; grep -v ' ram ' "$out/run.log" | tail -5; exit 1; }
echo "a cartridge of our own, lifted ($(grep -o '[0-9]* instructions lifted' "$out/build.log")): started, its RAM as worked out"
