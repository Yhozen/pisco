#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/atari2600.sh: a small Atari 2600 cartridge of our own (8 KB, E0 bank switching), made here, lifted and run on the
# Atari 2600 runtime in Node (no game files needed). Its frame loop counts frames and, from
# code in a switched-in slice called through a table of return addresses, works out values whose bytes are known
# (decimal arithmetic, an indirect indexed load, the flags PHP pushes, a read-modify-write of RAM, the slice a switch
# selected); its RAM (SW_TRACE=3) after a few frames must hold them.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
out=out/test-atari2600
mkdir -p "$out"
python3 -I - "$out/test.bin" <<'PY'
import sys

rom = bytearray(8192)
def put(slice_, window, code):   # code at a window address (0x1000-0x1fff) of a slice
    off = slice_ * 1024 + (window & 0x3FF)
    rom[off:off + len(code)] = code
def w(a): return bytes((a & 0xFF, a >> 8))
VSYNC, WSYNC = 0x00, 0x02

# slice 7, the last quarter (0x1c00): the reset code and the frame loop
reset = 0x1C00
loop = reset + 18
fixed = bytes([
    0x78, 0xD8, 0xA2, 0x00, 0x8A,          # sei; cld; ldx #0; txa
    0x95, 0x00, 0xE8, 0xD0, 0xFB,          # clear: sta 0,x; inx; bne clear
    0xCA, 0x9A,                            # dex; txs (sp = $ff)
    0x8D, 0xE0, 0x1F, 0x8D, 0xE2, 0x1F,    # sta $1fe0; sta $1fe2: slice 0, then 2, into the first quarter
    # loop: (reset + 18)
    0xA9, 0x02, 0x85, VSYNC, 0x85, WSYNC, 0x85, WSYNC, 0x85, WSYNC, 0xA9, 0x00, 0x85, VSYNC,
    0xE6, 0x80,                            # inc $80: frames
    0xA0, 0x02,                            # ldy #2: the second entry of the table
    0xB9] + list(w(0x1C80 + 1)) + [0x48,   # lda table+1,y; pha
    0xB9] + list(w(0x1C80)) + [0x48, 0x60, # lda table,y; pha; rts
])
put(7, reset, fixed)
back = reset + len(fixed)                  # where the routine comes back to
put(7, back, bytes([0xA2, 0xC0, 0x85, WSYNC, 0xCA, 0xD0, 0xFB,   # ldx #192; l: sta WSYNC; dex; bne l
                    0x4C]) + w(loop))      # jmp loop
put(7, 0x1C80, w(0x1D00 - 1) + w(0x1000 - 1))   # the table: entry 1 is slice 2's routine at 0x1000
put(7, 0x1D00, bytes([0x60]))
put(7, 0x1FFC, w(reset) + w(reset))
# slice 2, at 0x1000: the routine
data = 0x1100
routine = bytes([
    0xF8, 0xA9, 0x19, 0x18, 0x69, 0x28, 0x85, 0x81,   # sed; lda #$19; clc; adc #$28; sta $81  (decimal: $47)
    0xA9, 0x50, 0x38, 0xE9, 0x01, 0x85, 0x82, 0xD8,   # lda #$50; sec; sbc #$01; sta $82 (decimal: $49); cld
    0xA9, data & 0xFF, 0x85, 0x90, 0xA9, data >> 8, 0x85, 0x91,   # the pointer at $90
    0xA0, 0x03, 0xB1, 0x90, 0x85, 0x83,               # ldy #3; lda ($90),y; sta $83 ($7f)
    0x38, 0x08, 0x68, 0x85, 0x84,                     # sec; php; pla; sta $84 (N0 V0 1 B D0 I1 Z0 C1: $35)
    0xA9, 0x0F, 0x85, 0x85, 0x06, 0x85,               # lda #$0f; sta $85; asl $85 ($1e)
    0xAD, 0x00, 0x10, 0x85, 0x86,                     # lda $1000: this routine's first byte, of slice 2 ($f8)
    0x4C]) + w(back)
put(2, 0x1000, routine)
put(2, data, bytes([1, 2, 3, 0x7F]))
open(sys.argv[1], "wb").write(rom)
PY
BASE=atari-2600 tools/build-app.sh "$out/test.bin" "$out" > "$out/build.log" 2>&1 || { tail "$out/build.log"; exit 1; }
SW_TRACE=3 SW_MAX_FRAMES=4 SW_CLOCK=16667 timeout 60 node web/run-node.mjs "$out/app.wasm" "$out/test.bin" > "$out/run.log" 2>&1 || { tail "$out/run.log"; exit 1; }
# the last RAM logged: $80 counts the frames (at least 1 by then), $81-$86 what the code works out
line=$(grep -o 'ram [0-9]* [0-9a-f]*' "$out/run.log" | tail -1 | cut -d' ' -f3)
[ "$(printf %d 0x$(echo $line | cut -c1-2))" -ge 1 ] || { echo "RAM \$80 counted no frame: $line"; exit 1; }
got=$(echo $line | cut -c3-14)
# $81-$86: $47, $49, $7f, $35 (PHP's flags: B and the unused bit, I, C), $1e, $f8
want=47497f351ef8
[ "$got" = "$want" ] || { echo "RAM \$81-\$86: $got, not $want"; grep -v '^pisco: ram' "$out/run.log" | tail -5; exit 1; }
echo "an E0 cartridge of our own, lifted ($(grep -o '[0-9]* instructions lifted' "$out/build.log")): its RAM as worked out"
