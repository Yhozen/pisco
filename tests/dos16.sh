#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run a small real-mode program (16-bit code in an MZ file): what a real-mode DOS game asks of the lifter and
# of rt/dos. It exits with 42, or with the number of the check that failed:
#   1  the recipe's environment (run.env, SW_DOS_ENV) is in the program's, a BLASTER of its own in place of the runtime's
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
#  13  a call, an enter, a leave and a return with an operand-size prefix, 4 bytes each on the stack
#  14  int 0 of an `aam 0`, whose handler goes on past it
#  15  a handler that turns the clock's periodic interrupt off is not called again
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
e9 2a 02                     # jmp fail
31 ff                        # named: xor di, di
26 66 81 3d 00 41 32 32      # value: cmp dword ptr es:[di], 0x32324100
0f 84 1c 02                  # je fail
47                           # inc di
81 ff 00 04                  # cmp di, 0x400
72 ed                        # jb value
0e                           # push cs
1f                           # pop ds
0e                           # push cs
07                           # pop es
b3 02                        # mov bl, 2
e8 02 00                     # call outer
eb 08                        # jmp back
e8 03 00                     # outer: call inner
e9 04 02                     # jmp fail
58                           # inner: pop ax
c3                           # ret
b3 03                        # back: mov bl, 3
2e c7 06 4b 00 34 12         # mov word ptr cs:[patch + 1], 0x1234
b8 00 00                     # patch: mov ax, 0
3d 34 12                     # cmp ax, 0x1234
0f 85 ef 01                  # jne fail
b3 04                        # mov bl, 4
fc                           # cld
bf ea 02                     # mov di, offset made
b8 ac 24                     # mov ax, 0x24AC
ab                           # stosw
b8 0f 74                     # mov ax, 0x740F
ab                           # stosw
b8 01 aa                     # mov ax, 0xAA01
ab                           # stosw
b0 cb                        # mov al, 0xCB
aa                           # stosb
8c 0e da 02                  # mov [pointer + 2], cs
be b9 02                     # mov si, offset row
bf e8 02                     # mov di, offset out
ff 1e d8 02                  # call dword ptr [pointer]
ff 1e d8 02                  # call dword ptr [pointer]
81 ff e9 02                  # cmp di, offset out + 1
0f 85 c0 01                  # jne fail
80 3e e8 02 05               # cmp byte ptr [out], 5
0f 85 b7 01                  # jne fail
b3 05                        # mov bl, 5
b8 70 25                     # mov ax, 0x2570
ba a5 02                     # mov dx, offset clock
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
0f 87 89 01                  # ja fail
81 3e dc 02 80 00            # cmp word ptr [count], 128
72 eb                        # jb ticks
83 f8 02                     # cmp ax, 2
0f 82 7a 01                  # jb fail
b3 06                        # mov bl, 6
ba da 03                     # mov dx, 0x3DA
b9 60 ea                     # mov cx, 60000
ec                           # shown: in al, dx
a8 08                        # test al, 8
e0 fb                        # loopnz shown
0f 85 69 01                  # jnz fail
b9 60 ea                     # mov cx, 60000
ec                           # blank: in al, dx
a8 08                        # test al, 8
e1 fb                        # loopz blank
0f 84 5d 01                  # jz fail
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
0f 85 1d 01                  # jne fail
b3 08                        # mov bl, 8
0e                           # push cs
1f                           # pop ds
b8 1c 35                     # mov ax, 0x351C
cd 21                        # int 0x21
2e 89 1e a1 02               # mov cs:[chain + 1], bx
2e 8c 06 a3 02               # mov cs:[chain + 3], es
b3 08                        # mov bl, 8
ba 9b 02                     # mov dx, offset hook
b8 1c 25                     # mov ax, 0x251C
cd 21                        # int 0x21
31 c0                        # xor ax, ax
8e c0                        # mov es, ax
26 8b 0e 6c 04               # mov cx, es:[0x46C]
83 c1 02                     # add cx, 2
e8 45 01                     # call two
e8 38 01                     # call one
83 3e de 02 00               # cmp word ptr [hooked], 0
0f 84 e5 00                  # je fail
b3 09                        # mov bl, 9
2e c6 06 69 01 12            # mov byte ptr cs:[number + 1], 0x12
31 c0                        # xor ax, ax
cd 60                        # number: int 0x60
3d 7f 02                     # cmp ax, 639
0f 85 d2 00                  # jne fail
b3 0a                        # mov bl, 10
b8 00 30                     # mov ax, 0x3000
8e d8                        # mov ds, ax
c6 06 00 90 2a               # mov byte ptr [0x9000], 42
2e c7 06 86 01 00 90         # mov word ptr cs:[far_off + 2], 0x9000
8a 3e 00 10                  # far_off: .byte 0x8A, 0x3E, 0, 0x10
0e                           # push cs
1f                           # pop ds
80 ff 2a                     # cmp bh, 42
0f 85 b2 00                  # jne fail
b3 0b                        # mov bl, 11
66 b9 a0 86 01 00            # mov ecx, 100000
e8 03 00                     # again: call drop
e9 a4 00                     # jmp fail
58                           # drop: pop ax
66 49                        # dec ecx
75 f5                        # jnz again
b3 0c                        # mov bl, 12
be 04 00                     # mov si, 4
31 c0                        # xor ax, ax
2e ff a4 e2 02               # jmp word ptr cs:[cases + si]
40                           # case0: inc ax
40                           # case1: inc ax
83 c0 05                     # case2: add ax, 5
83 f8 05                     # cmp ax, 5
0f 85 87 00                  # jne fail
b3 0d                        # mov bl, 13
89 e6                        # mov si, sp
68 34 12                     # push 0x1234
66 e8 80 00 00 00            # calll wide
58                           # pop ax
3d 34 12                     # cmp ax, 0x1234
75 74                        # jne fail
39 e6                        # cmp si, sp
75 70                        # jne fail
89 ef                        # mov di, bp
66 81 cd 00 00 05 00         # or ebp, 0x50000
e8 7a 00                     # call framed
39 e6                        # cmp si, sp
75 60                        # jne fail
39 ef                        # cmp di, bp
75 5c                        # jne fail
b3 0e                        # mov bl, 14
b8 00 25                     # mov ax, 0x2500
ba 67 02                     # mov dx, offset divided
cd 21                        # int 0x21
b0 07                        # mov al, 7
d4 00                        # aam 0
83 3e e0 02 01               # cmp word ptr [skipped], 1
75 47                        # jne fail
b3 0f                        # mov bl, 15
b0 0b                        # mov al, 0x0B
e6 70                        # out 0x70, al
b0 02                        # mov al, 2
e6 71                        # out 0x71, al
b8 70 25                     # mov ax, 0x2570
ba 75 02                     # mov dx, offset twice
cd 21                        # int 0x21
c7 06 dc 02 00 00            # mov word ptr [count], 0
b0 0a                        # mov al, 0x0A
e6 70                        # out 0x70, al
b0 23                        # mov al, 0x23
e6 71                        # out 0x71, al
b0 0b                        # mov al, 0x0B
e6 70                        # out 0x70, al
b0 42                        # mov al, 0x42
e6 71                        # out 0x71, al
26 8b 0e 6c 04               # mov cx, es:[0x46C]
83 c1 03                     # add cx, 3
26 39 0e 6c 04               # wait: cmp es:[0x46C], cx
72 f9                        # jb wait
83 3e dc 02 02               # cmp word ptr [count], 2
75 09                        # jne fail
ba bb 02                     # mov dx, offset text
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
66 c8 08 00 02               # framed: enterl $8, $2
66 39 6e f8                  # cmp [bp - 8], ebp
75 df                        # jne fail
66 c9                        # leavel
c3                           # ret
55                           # divided: push bp
89 e5                        # mov bp, sp
83 46 02 02                  # add word ptr [bp + 2], 2
5d                           # pop bp
2e ff 06 e0 02               # inc word ptr cs:[skipped]
cf                           # iret
50                           # twice: push ax
2e ff 06 dc 02               # inc word ptr cs:[count]
2e 83 3e dc 02 02            # cmp word ptr cs:[count], 2
75 08                        # jne more
b0 0b                        # mov al, 0x0B
e6 70                        # out 0x70, al
b0 02                        # mov al, 2
e6 71                        # out 0x71, al
eb 1e                        # more: jmp clock_ack
26 a1 6c 04                  # one: mov ax, es:[0x46C]
39 c8                        # cmp ax, cx
73 05                        # jae over
eb 00                        # jmp two
42                           # two: inc dx
eb f3                        # jmp one
c3                           # over: ret
2e ff 06 de 02               # hook: inc word ptr cs:[hooked]
ea 00 00 00 00               # chain: .byte 0xEA, 0, 0, 0, 0
50                           # clock: push ax
2e ff 06 dc 02               # inc word ptr cs:[count]
b0 0c                        # clock_ack: mov al, 0x0C
e6 70                        # out 0x70, al
e4 71                        # in al, 0x71
b0 20                        # mov al, 0x20
e6 a0                        # out 0xA0, al
e6 20                        # out 0x20, al
58                           # pop ax
cf                           # iret
10 25                        # row: .byte 0x10, 0x25
72 65 61 6c 20 6d 6f 64 65 3a 20 61 6c 6c 20 63 68 65 63 6b 73 20 70 61 73 73 0d 0a 24 # text: .ascii "real mode: all checks pass\r\n$"
ea 02 00 00                  # pointer: .word made, 0
00 00                        # count: .word 0
00 00                        # hooked: .word 0
00 00                        # skipped: .word 0
b0 01 b1 01 b2 01            # cases: .word case0, case1, case2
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
SW_STRICT=1 SW_CLOCK=16667 SW_DOS_ENV=$'FIRST=1\nTWO=2\nBLASTER=A240' timeout 30 node web/run-node.mjs "$out/real/app.wasm" "$out/real.exe" > "$out/run.log" 2>&1 || status=$?
[ "$status" = 42 ] || { echo "real mode: got exit $status, expected 42 (1 to 15: the check that failed)" >&2; tail -5 "$out/run.log" >&2; exit 1; }
grep -q 'real mode: all checks pass' "$out/run.log" || { echo "real mode: nothing printed" >&2; exit 1; }
echo "DOS: a real-mode program: its returns, its patched and its written code, the clock's interrupt, the retrace, expanded memory, loops over functions, a jump's table"
