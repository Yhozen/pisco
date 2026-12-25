#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run a small real-mode program (16-bit code in an MZ file): what a real-mode DOS game asks of the lifter and
# of rt/dos. It exits with 42, or with the number of the check that failed:
#   1  the recipe's environment (run.env, SW_DOS_ENV) is in the program's
#   2  a routine that drops its return address goes back to its caller's caller
#   3  an operand the program writes over is read where the instruction runs
#   4  code the program writes as it runs, one row of a scaled picture (Arena's), is run, its zero flag from an `and` too
#   5  the clock's periodic interrupt (IRQ 8) comes 1,024 times a second beside the timer's 18.2
#   6  the VGA's retrace bit goes on and off
#   7  two pages of expanded memory keep what each was given
# (assembled with GNU as, `.code16`; the source is beside its bytes, so that the test needs no assembler)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
cd "$root"
out=out/test-dos16
mkdir -p "$out"
python3 - "$out" <<'PY'
from pathlib import Path
import struct
import sys

code = bytes.fromhex("".join(line.split("#")[0] for line in r"""
b3 01                        # start: mov bl, 1
8e 06 2c 00                  # mov es, [0x2C]
31 ff                        # xor di, di
26 81 3d 54 57               # env: cmp word ptr es:[di], 0x5754
74 0a                        # je named
47                           # inc di
81 ff 00 04                  # cmp di, 0x400
72 f2                        # jb env
e9 f7 00                     # jmp fail
0e                           # named: push cs
1f                           # pop ds
0e                           # push cs
07                           # pop es
b3 02                        # mov bl, 2
e8 02 00                     # call outer
eb 08                        # jmp back
e8 03 00                     # outer: call inner
e9 e6 00                     # jmp fail
58                           # inner: pop ax
c3                           # ret
b3 03                        # back: mov bl, 3
2e c7 06 36 00 34 12         # mov word ptr cs:[patch + 1], 0x1234
b8 00 00                     # patch: mov ax, 0
3d 34 12                     # cmp ax, 0x1234
0f 85 d1 00                  # jne fail
b3 04                        # mov bl, 4
fc                           # cld
bf 51 01                     # mov di, offset made
b8 ac 24                     # mov ax, 0x24AC
ab                           # stosw
b8 0f 74                     # mov ax, 0x740F
ab                           # stosw
b8 01 aa                     # mov ax, 0xAA01
ab                           # stosw
b0 cb                        # mov al, 0xCB
aa                           # stosb
8c 0e 4b 01                  # mov [pointer + 2], cs
be 2a 01                     # mov si, offset row
bf 4f 01                     # mov di, offset out
ff 1e 49 01                  # call dword ptr [pointer]
ff 1e 49 01                  # call dword ptr [pointer]
81 ff 50 01                  # cmp di, offset out + 1
0f 85 a2 00                  # jne fail
80 3e 4f 01 05               # cmp byte ptr [out], 5
0f 85 99 00                  # jne fail
b3 05                        # mov bl, 5
b8 70 25                     # mov ax, 0x2570
ba 16 01                     # mov dx, offset clock
cd 21                        # int 0x21
e4 a1                        # in al, 0xA1
24 fe                        # and al, 0xFE
e6 a1                        # out 0xA1, al
b0 0b                        # mov al, 0x0B
e6 70                        # out 0x70, al
b0 42                        # mov al, 0x42
e6 71                        # out 0x71, al
31 c0                        # xor ax, ax
8e c0                        # mov es, ax
26 8b 0e 6c 04               # mov cx, es:[0x46C]
26 a1 6c 04                  # ticks: mov ax, es:[0x46C]
29 c8                        # sub ax, cx
83 f8 06                     # cmp ax, 6
77 6d                        # ja fail
81 3e 4d 01 80 00            # cmp word ptr [count], 128
72 ed                        # jb ticks
83 f8 02                     # cmp ax, 2
72 60                        # jb fail
b3 06                        # mov bl, 6
ba da 03                     # mov dx, 0x3DA
b9 60 ea                     # mov cx, 60000
ec                           # shown: in al, dx
a8 08                        # test al, 8
e0 fb                        # loopnz shown
75 51                        # jnz fail
b9 60 ea                     # mov cx, 60000
ec                           # blank: in al, dx
a8 08                        # test al, 8
e1 fb                        # loopz blank
74 47                        # jz fail
b3 07                        # mov bl, 7
53                           # push bx
b4 43                        # mov ah, 0x43
bb 02 00                     # mov bx, 2
cd 67                        # int 0x67
b8 00 44                     # mov ax, 0x4400
31 db                        # xor bx, bx
cd 67                        # int 0x67
b4 41                        # mov ah, 0x41
cd 67                        # int 0x67
8e c3                        # mov es, bx
26 c7 06 00 00 11 11         # mov word ptr es:[0], 0x1111
b8 00 44                     # mov ax, 0x4400
bb 01 00                     # mov bx, 1
cd 67                        # int 0x67
26 c7 06 00 00 22 22         # mov word ptr es:[0], 0x2222
b8 00 44                     # mov ax, 0x4400
31 db                        # xor bx, bx
cd 67                        # int 0x67
5b                           # pop bx
26 81 3e 00 00 11 11         # cmp word ptr es:[0], 0x1111
75 09                        # jne fail
ba 2c 01                     # mov dx, offset text
b4 09                        # mov ah, 9
cd 21                        # int 0x21
b3 2a                        # mov bl, 42
88 d8                        # fail: mov al, bl
b4 4c                        # mov ah, 0x4C
cd 21                        # int 0x21
50                           # clock: push ax
2e ff 06 4d 01               # inc word ptr cs:[count]
b0 0c                        # mov al, 0x0C
e6 70                        # out 0x70, al
e4 71                        # in al, 0x71
b0 20                        # mov al, 0x20
e6 a0                        # out 0xA0, al
e6 20                        # out 0x20, al
58                           # pop ax
cf                           # iret
10 25                        # row: .byte 0x10, 0x25
72 65 61 6c 20 6d 6f 64 65 3a 20 61 6c 6c 20 63 68 65 63 6b 73 20 70 61 73 73 0d 0a 24 # text: .ascii "real mode: all checks pass\r\n$"
51 01 00 00                  # pointer: .word made, 0
00 00                        # count: .word 0
00 00                        # out: .word 0
00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 00 # made: .skip 16
""".splitlines()))
size = 32 + len(code)
# the MZ header: 2 paragraphs, no relocations, the stack 1 KiB above the code
stack = len(code) + 15 >> 4
header = struct.pack("<14H4x", 0x5A4D, size % 512, (size + 511) // 512, 0, 2, 0x40, 0xFFFF, stack, 0x400, 0, 0, 0, 0x1C, 0)
Path(sys.argv[1], "real.exe").write_bytes(header + code)
PY

tools/build-app.sh "$out/real.exe" "$out/real" > "$out/build.log" 2>&1 || { tail -5 "$out/build.log"; exit 1; }
status=0
SW_STRICT=1 SW_CLOCK=16667 SW_DOS_ENV=$'FIRST=1\nTWO=2' timeout 30 node web/run-node.mjs "$out/real/app.wasm" "$out/real.exe" > "$out/run.log" 2>&1 || status=$?
[ "$status" = 42 ] || { echo "real mode: got exit $status, expected 42 (1 to 7: the check that failed)" >&2; tail -5 "$out/run.log" >&2; exit 1; }
grep -q 'real mode: all checks pass' "$out/run.log" || { echo "real mode: nothing printed" >&2; exit 1; }
echo "DOS: a real-mode program: its returns, its patched and its written code, the clock's interrupt, the retrace, expanded memory"
