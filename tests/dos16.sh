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
#   8  a loop over two functions takes interrupts; a far jump the program writes over chains to the old handler
#   9  an interrupt's number the program writes over
#  10  a displacement written over, of 8000h or more, wraps in its segment
#  11  100,000 calls whose return address is dropped do not fill the C stack
#  12  a table's case that the one before it falls into
#  13  a call, a leave and a return with an operand-size prefix, 4 bytes each on the stack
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
e9 a5 01                     # jmp fail
0e                           # named: push cs
1f                           # pop ds
0e                           # push cs
07                           # pop es
b3 02                        # mov bl, 2
e8 02 00                     # call outer
eb 08                        # jmp back
e8 03 00                     # outer: call inner
e9 94 01                     # jmp fail
58                           # inner: pop ax
c3                           # ret
b3 03                        # back: mov bl, 3
2e c7 06 36 00 34 12         # mov word ptr cs:[patch + 1], 0x1234
b8 00 00                     # patch: mov ax, 0
3d 34 12                     # cmp ax, 0x1234
0f 85 7f 01                  # jne fail
b3 04                        # mov bl, 4
fc                           # cld
bf 2f 02                     # mov di, offset made
b8 ac 24                     # mov ax, 0x24AC
ab                           # stosw
b8 0f 74                     # mov ax, 0x740F
ab                           # stosw
b8 01 aa                     # mov ax, 0xAA01
ab                           # stosw
b0 cb                        # mov al, 0xCB
aa                           # stosb
8c 0e 21 02                  # mov [pointer + 2], cs
be 00 02                     # mov si, offset row
bf 2d 02                     # mov di, offset out
ff 1e 1f 02                  # call dword ptr [pointer]
ff 1e 1f 02                  # call dword ptr [pointer]
81 ff 2e 02                  # cmp di, offset out + 1
0f 85 50 01                  # jne fail
80 3e 2d 02 05               # cmp byte ptr [out], 5
0f 85 47 01                  # jne fail
b3 05                        # mov bl, 5
b8 70 25                     # mov ax, 0x2570
ba ec 01                     # mov dx, offset clock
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
0f 87 19 01                  # ja fail
81 3e 23 02 80 00            # cmp word ptr [count], 128
72 eb                        # jb ticks
83 f8 02                     # cmp ax, 2
0f 82 0a 01                  # jb fail
b3 06                        # mov bl, 6
ba da 03                     # mov dx, 0x3DA
b9 60 ea                     # mov cx, 60000
ec                           # shown: in al, dx
a8 08                        # test al, 8
e0 fb                        # loopnz shown
0f 85 f9 00                  # jnz fail
b9 60 ea                     # mov cx, 60000
ec                           # blank: in al, dx
a8 08                        # test al, 8
e1 fb                        # loopz blank
0f 84 ed 00                  # jz fail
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
0f 85 ad 00                  # jne fail
b3 08                        # mov bl, 8
0e                           # push cs
1f                           # pop ds
b8 1c 35                     # mov ax, 0x351C
cd 21                        # int 0x21
2e 89 1e e8 01               # mov cs:[chain + 1], bx
2e 8c 06 ea 01               # mov cs:[chain + 3], es
b3 08                        # mov bl, 8
ba e2 01                     # mov dx, offset hook
b8 1c 25                     # mov ax, 0x251C
cd 21                        # int 0x21
31 c0                        # xor ax, ax
8e c0                        # mov es, ax
26 8b 0e 6c 04               # mov cx, es:[0x46C]
83 c1 02                     # add cx, 2
e8 a1 00                     # call two
e8 94 00                     # call one
83 3e 25 02 00               # cmp word ptr [hooked], 0
74 77                        # je fail
b3 09                        # mov bl, 9
2e c6 06 52 01 12            # mov byte ptr cs:[number + 1], 0x12
31 c0                        # xor ax, ax
cd 60                        # number: int 0x60
3d 7f 02                     # cmp ax, 639
75 66                        # jne fail
b3 0a                        # mov bl, 10
b8 00 30                     # mov ax, 0x3000
8e d8                        # mov ds, ax
c6 06 00 90 2a               # mov byte ptr [0x9000], 42
2e c7 06 6d 01 00 90         # mov word ptr cs:[far_off + 2], 0x9000
8a 3e 00 10                  # far_off: .byte 0x8A, 0x3E, 0, 0x10
0e                           # push cs
1f                           # pop ds
80 ff 2a                     # cmp bh, 42
75 48                        # jne fail
b3 0b                        # mov bl, 11
66 b9 a0 86 01 00            # mov ecx, 100000
e8 02 00                     # again: call drop
eb 3b                        # jmp fail
58                           # drop: pop ax
66 49                        # dec ecx
75 f6                        # jnz again
b3 0c                        # mov bl, 12
be 04 00                     # mov si, 4
31 c0                        # xor ax, ax
2e ff a4 27 02               # jmp word ptr cs:[cases + si]
40                           # case0: inc ax
40                           # case1: inc ax
83 c0 05                     # case2: add ax, 5
83 f8 05                     # cmp ax, 5
75 20                        # jne fail
b3 0d                        # mov bl, 13
89 e6                        # mov si, sp
68 34 12                     # push 0x1234
66 e8 19 00 00 00            # calll wide
58                           # pop ax
3d 34 12                     # cmp ax, 0x1234
75 0d                        # jne fail
39 e6                        # cmp si, sp
75 09                        # jne fail
ba 02 02                     # mov dx, offset text
b4 09                        # mov ah, 9
cd 21                        # int 0x21
b3 2a                        # mov bl, 42
88 d8                        # fail: mov al, bl
b4 4c                        # mov ah, 0x4C
cd 21                        # int 0x21
66 55                        # wide: push ebp
89 e5                        # mov bp, sp
8b 46 08                     # mov ax, [bp + 8]
3d 34 12                     # cmp ax, 0x1234
75 ee                        # jne fail
66 c9                        # leavel
66 c3                        # retl
26 a1 6c 04                  # one: mov ax, es:[0x46C]
39 c8                        # cmp ax, cx
73 05                        # jae over
eb 00                        # jmp two
42                           # two: inc dx
eb f3                        # jmp one
c3                           # over: ret
2e ff 06 25 02               # hook: inc word ptr cs:[hooked]
ea 00 00 00 00               # chain: .byte 0xEA, 0, 0, 0, 0
50                           # clock: push ax
2e ff 06 23 02               # inc word ptr cs:[count]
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
2f 02 00 00                  # pointer: .word made, 0
00 00                        # count: .word 0
00 00                        # hooked: .word 0
94 01 95 01 96 01            # cases: .word case0, case1, case2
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
[ "$status" = 42 ] || { echo "real mode: got exit $status, expected 42 (1 to 13: the check that failed)" >&2; tail -5 "$out/run.log" >&2; exit 1; }
grep -q 'real mode: all checks pass' "$out/run.log" || { echo "real mode: nothing printed" >&2; exit 1; }
echo "DOS: a real-mode program: its returns, its patched and its written code, the clock's interrupt, the retrace, expanded memory, loops over functions, a jump's table"
