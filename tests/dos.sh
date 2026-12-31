#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Build and run small LE programs. Two must carry CF into a separate lifted entry. One calls a routine that only a field
# with its address leads to. The fourth writes over its own code as the Build engine and Apogee's sound library do, and
# uses a VESA mode, a Sound Blaster 16 and a file opened for reading and writing; it ends with 42, or with the number of
# the check that failed. The others make an instruction the lifter did not lift: each must stop where it is, and not run
# what was linked. `made` runs code it makes in its data. `ticks` counts the timer's interrupts: one at a time and, by a
# recipe's quirk, five.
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
data = 0x400
image = bytearray(data)
image[:2] = b"MZ"
struct.pack_into("<I", image, 0x3C, header)
image[header:header + 4] = b"LE\0\0"
struct.pack_into("<H", image, header + 8, 2)
for offset, value in {
    0x14: 1, 0x18: 1, 0x20: 1, 0x24: 0x2000, 0x28: 0x1000,
    0x40: 0xB0, 0x44: 1, 0x48: 0xC8, 0x68: 0xCC, 0x6C: 0xD4, 0x80: data,
}.items():
    struct.pack_into("<I", image, header + offset, value)
struct.pack_into("<6I", image, header + 0xB0, 0x2000, 0x10000, 7, 1, 1, 0)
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

# A routine in a data object, behind a table of words that read as code has an instruction over its first byte. Its
# address is only stored in a field and called there, as Daggerfall's texture mappers are. It gives the 42.
code = bytes.fromhex("be 00000000 c7463c 00000000 0fb71d 00000000 ff563c b44c cd21")
module = bytes.fromhex("0000 0500 b82a000000 c3").ljust(0x200, b"\0")
hook = bytearray(image)
for offset, value in {0x14: 2, 0x2C: len(module), 0x44: 2, 0x48: 0xE0, 0x68: 0xE8, 0x6C: 0xF4}.items():
    struct.pack_into("<I", hook, header + offset, value)
struct.pack_into("<12I", hook, header + 0xB0, 0x2000, 0x10000, 7, 1, 1, 0, 0x1000, 0x20000, 3, 2, 1, 0)
fixups = b"".join(struct.pack("<BBHBH", 7, 0, at, 2, target) for at, target in ((1, 0x100), (8, 4), (15, 0)))
hook[header + 0xE0:header + 0xE8] = bytes((0, 0, 1, 0, 0, 0, 2, 0))
struct.pack_into("<3I", hook, header + 0xE8, 0, len(fixups), len(fixups))
hook[header + 0xF4:header + 0xF4 + len(fixups)] = fixups
(out / "hook.exe").write_bytes(hook + code.ljust(0x1000, b"\0") + module)

# Code the program makes as it runs, as Daggerfall scales a picture: a row of three columns, each `mov al,[esi+n]`, a `jz`
# over the rest for 0 and one for 255, a table, and stores of 3 bytes. Its bytes lie in the data in disguise. Only the
# third column may draw: 3 times 14. The CF its last compare leaves is looked at too. In `made-stop` a `nop`, which that
# code never has, stands for the `ret`: the app must stop there. `made-empty` is a row of no columns, a `ret` alone: it
# returns with the flags as they were, which this program ends with 1 for.
row = b"".join(bytes.fromhex("8a86") + struct.pack("<I", n) + bytes.fromhex("0ac0 7414 3cff 7410 d7 8887") + struct.pack("<I", 3 * n)
               + bytes.fromhex("8ae0 668987") + struct.pack("<I", 3 * n + 1) for n in range(3))
code = bytes.fromhex("be 00000000 bf 00000000 b9 60000000 ac 3455 8807 47 e2f8 83ef60 bd 00000000 897d3c"
                     "be 00000000 bf 00000000 bb 00000000 ff553c 7315 31c0 b9 09000000 31d2 8a540fff 01d0 e2f8 b44c cd21 b001 ebf8")
targets = (0, 0x80, 0x24, 0x70, 0xF0, 0x100)   # the row in disguise; where it is made; a field 3Ch behind; the picture; the screen; the table
places = [1, 6, 27, 35, 40, 45]
fixups = b"".join(struct.pack("<BBHBH", 7, 0, at, 2, target) for at, target in zip(places, targets))
made = bytearray(hook)
struct.pack_into("<I", made, header + 0x2C, 0x200)
struct.pack_into("<3I", made, header + 0xE8, 0, len(fixups), len(fixups))
made[header + 0xF4:header + 0xF4 + len(fixups)] = fixups
for name, row, last in ("made", row, 0xC3), ("made-empty", b"", 0xC3), ("made-stop", row, 0x90):
    module = bytearray(0x200)
    module[:0x60] = bytes(b ^ 0x55 for b in (row + bytes([last])).ljust(0x60, b"\0"))
    module[0x70:0x73] = bytes((0, 255, 2))
    module[0x100], module[0x102], module[0x1FF] = 1, 14, 1
    (out / (name + ".exe")).write_bytes(made + code.ljust(0x1000, b"\0") + module)
(out / "made-stop.at").write_text(f"not known, at 0x{0x120080 + len(row):x}\n")   # (loaded 1 MiB up)

# The programs below: bytes in hex, `name:` a label, `<name+n>` its address (with a fixup), `>name` a 32-bit distance.
selector = '''31c0 b901000000 cd31 89c6 89c3 b807000000 b911000000 ba00100000 cd31 b808000000 31c9 baff0f0000 cd31 89e7 8cd1'''
end = " bd2a000000 fail: 89e8 b44c cd21 data: 5a000000 save: 0000000000000000 name: 542e544d5000 text: 41425a buffer: 0000"
source = '''
  bd01000000                          ; 1: a double shift's count is written (the engine's flat sprites)
  c605<count>08 b811000000 ba000000ab 0fa4d0 count: 04 3dab110000 0f85>fail
  bd02000000                          ; 2: a ModRM byte is written: mov ah,[edi] made mov al,[edi]
  bf<data> 31c0 c605<modrm+1>07 modrm: 8a27 83f85a 0f85>fail
  bd03000000                          ; 3: a field written through a register
  b978563412 b8<field> 8908 ba field: 00000000 81fa78563412 0f85>fail
  bd04000000                          ; 4: a jump to one of 32 cases, 8 bytes apart, with no table
  b202 c0e203 31c0 8ac2 05<cases> ffe0 align: cases: CASES after: 80f902 0f85>fail
  bd05000000                          ; 5: pushfd and popfd keep the interrupt flag
  fb 9c fa 9d 9c 58 a900020000 0f84>fail fa 9c 58 a900020000 0f85>fail fb
  fb 669c fa 669d 9c 58 a900020000 0f84>fail
  bd06000000                          ; 6: a stack in a selector with a base: mov ss, mov esp
  SELECTOR 8ed6 bc00010000 6867452301 8ed1 89fc 813d<stack+fc>67452301 0f85>fail
  bd0a000000                          ; 10: the same by pop ss
  56 17 bc00020000 6867452301 8ed1 89fc 813d<stack+1fc>67452301 0f85>fail
  bd0b000000                          ; 11: the same with ESP first
  bc00030000 8ed6 6867452301 8ed1 89fc 813d<stack+2fc>67452301 0f85>fail
  bd0c000000                          ; 12: saved on that stack, loaded again by lss
  8ed6 bc00040000 6867452301 8cd0 a3<save+4> 8925<save> 8ed1 89fc 0fb225<save> 5b 8ed1 89fc 81fb67452301 0f85>fail
  bd0d000000                          ; 13: a word written from the opcode on, over the immediate
  66c705<word>b02a word: b000 3c2a 0f85>fail
  bd0e000000                          ; 14: four bytes written over two instructions' fields
  31c0 c705<two+1>2ab42b90 two: b000 b400 90 3d2a2b0000 0f85>fail
  bd0f000000                          ; 15: a jump's distance written on a path not taken
  31c0 85c0 0f84>jump a3<jump+1> jump: e9>on 90 on:
  bd10000000                          ; 16: a field written through a register that moves
  b978563412 b8<moved> 83c001 48 8908 ba moved: 00000000 81fa78563412 0f85>fail
  bd07000000                          ; 7: VESA mode 103h with a linear frame buffer, set and asked for
  b8024f0000 bb03410000 cd10 6683f84f 0f85>fail b8034f0000 31db cd10 6681fb0341 0f85>fail
  bd08000000                          ; 8: a Sound Blaster 16 answers: AAh after a reset, version 4
  66ba2602 b001 ee b000 ee b22a ec 3caa 0f85>fail b22c b0e1 ee b22a ec 3c04 0f85>fail
  bd09000000                          ; 9: a file open for reading and writing: the first write goes where the reading was
  b43c 31c9 ba<name> cd21 0f82>fail 89c3 b440 b902000000 ba<text> cd21 b43e cd21
  b8023d0000 ba<name> cd21 0f82>fail 89c3 b43f b901000000 ba<buffer> cd21 b440 b901000000 ba<text+2> cd21
  b442 b000 31c9 31d2 cd21 b43f b902000000 ba<buffer> cd21 b43e cd21 66813d<buffer>415a 0f85>fail
  bd11000000                          ; 17: a pushed constant is written, of 4 bytes and of 1
  c705<push4+1>78563412 push4: 6805000000 58 3d78563412 0f85>fail c605<push1+1>f9 push1: 6a05 58 83f8f9 0f85>fail
  bd12000000                          ; 18: a field written through a register loaded by lea
  8d05<byl+1> c60007 31c0 byl: b801000000 83f807 0f85>fail
  bd13000000                          ; 19: a routine that is written, copied and called there, its field the copy's; it
                                      ;     calls one that is not copied, with a written jump on a path not taken
  1e 07 c705<rtn+5>03000000 be<rtn> bf<stack+500> b914000000 f3a4 c705<rtn+5>04000000 b8<stack+500> ffd0 83f808 0f85>fail
  31c0 85c0 0f84>skip a3<J+1> skip: e9>copied align: rtn: 31db 31d2 b901000000 ba<other> ffd2 01c8 c3 align:
  other: b805000000 J: e9>back back: c3 copied:
  bd14000000                          ; 20: the timer's handler, with such a jump, while a copy runs
  31c0 85c0 0f84>set a3<K+1> set: b805020000 b308 8cc9 ba<isr> cd31 be<wait> bf<stack+600> b910000000 f3a4
  c705<save>00000000 b8<stack+600> ffd0 833d<save>00 0f84>fail e9>timed align: wait: b900008000 49 75fd c3 align:
  isr: ff05<save> K: e9>out out: 50 b020 e620 58 cf timed:
  bd15000000                          ; 21: a routine reached by its address, with a byte of data before it, its first byte written
  c605<r>90 0fb605<tab> b8<r> ffd0 83f805 0f85>fail e9>last align: c3 tab: 05 r: 90 b805000000 c3 last:
  bd16000000                          ; 22: the same, the byte read through a register
  c605<s>90 be<bab> 0fb606 b8<s> ffd0 83f805 0f85>fail e9>read align: c3 bab: 05 s: 90 b805000000 c3 read:
  bd17000000                          ; 23: a routine copied in two parts, a function of its own in the second
  c705<p2+1>03000000 be<p1> bf<stack+500> b910000000 f3a4 b910000000 f3a4 c705<p2+1>04000000 31f6 e8>p2 b8<stack+500>
  ffd0 83f807 0f85>fail e9>parts align: p1: 90909090 31c0 e8>p2 83c004 c3 90 p2: b801000000 c3 909090909090909090909090 parts:
  bd18000000                          ; 24: the timer's handler calls the original while its copy runs
  b805020000 b308 8cc9 ba<tick> cd31 c705<fld+1>03000000 be<spin> bf<stack+600> b920000000 f3a4 c705<fld+1>04000000
  c705<save>00000000 b900008000 b8<stack+600> ffd0 83fe03 0f85>fail 833d<save>04 0f85>fail e9>ticked align:
  spin: 90909090 49 75fd fld: be01000000 c3 9090909090909090909090909090909090909090
  tick: 60 b901000000 e8>spin 8935<save> b020 e620 61 cf ticked:
  bd19000000                          ; 25: two routines side by side, each copied by its own, over a third copied there before
  be<rz> bf<stack+510> b910000000 f3a4 b8<stack+510> ffd0 83f809 0f85>fail be<ra> bf<stack+500> b910000000 f3a4
  be<rb> bf<stack+510> b910000000 f3a4 b8<stack+500> ffd0 83f803 0f85>fail b8<stack+510> ffd0 83f804 0f85>fail e9>beside
  align: ra: 53 90909090 b803000000 5b c3 90909090 rb: 53 90909090 b804000000 5b c3 90909090 9090909090909090
  rz: 53 90909090 b809000000 5b c3 90909090 beside:
  bd1a000000                          ; 26: a field whose address is also given to a routine that writes there; linked, it looks like a call
  c705<h+1>07000000 31c9 b8<host> ffd0 83f807 0f85>fail b8<h+1> bb08000000 e8>patch 31c9 b8<host> ffd0 83f808 0f85>fail
  e9>given align: patch: 8918 c3 align: host: 53 51 31c9 h: b8e8050000 00c9 bb909090b8 59 5b c3 90909090909090 align: given:
  bd1b000000                          ; 27: CS after an interrupt, in code called through a selector of its own
  b805020000 b308 8cc9 ba<beat> cd31 8ccb b80a000000 cd31 0f82>fail 66a3<fp+4> c705<fp><far> 31c0 85c0 0f84>k e8>far
  k: c705<save>00000000 ff1d<fp> e9>back2 align: far: 53 5b 8cc8 89c6 b900008000 lp: 49 0f85>lp 833d<save>00 0f84>fail
  8cc8 39f0 0f85>fail cb align: beat: ff05<save> 50 b020 e620 58 cf fp: 0000000000000000 back2:
  bd1c000000                          ; 28: a routine copied in two parts, right after another one
  c705<ph+1>03000000 be<pa> bf<stack+700> b910000000 f3a4 be<pb> bf<stack+710> b910000000 f3a4 b910000000 f3a4
  c705<ph+1>04000000 b8<stack+710> ffd0 83f803 0f85>fail e9>after2 align: pa: 53 90909090 b803000000 5b c3 90909090
  pb: 53 90909090 e8>ph 5b c3 90909090 ph: b801000000 c3 90909090909090909090 after2:
  bd1d000000                          ; 29: a field that, linked, looks like a call into an instruction of a routine that is called
  b8<cz> ffd0 83f82b 0f85>fail e8>ct 3d90909068 0f85>fail c705<ch+1>07000000 31c9 b8<cx> ffd0 83f807 0f85>fail
  b8<ch+1> bb08000000 e8>patch 31c9 b8<cx> ffd0 83f808 0f85>fail e9>con align: cx: e8>cy c3 align:
  cy: 53 51 31c9 ch: b8e80f0000 00c9 bb909090b8 59 5b c3 align: ct: b890909068 c3 cz: 909090 b82b000000 c3 align: con:
  bd1e000000                          ; 30: the same, the routine reached by its address
  b8<sz> ffd0 83f82b 0f85>fail b8<st> ffd0 3d90909068 0f85>fail c705<sh+1>07000000 31c9 b8<sx> ffd0 83f807 0f85>fail
  b8<sh+1> bb08000000 e8>patch 31c9 b8<sx> ffd0 83f808 0f85>fail e9>son align: sx: e8>sy c3 align:
  sy: 53 51 31c9 sh: b8e80f0000 00c9 bb909090b8 59 5b c3 align: st: b890909068 c3 sz: 909090 b82b000000 c3 align: son:
  bd1f000000                          ; 31: loop, loope, loopne and jcxz with the prefix 67h count in CX, and leave the rest of ECX
  b903000100 31c0 lx: 40 67e2fc 83f803 0f85>fail 81f900000100 0f85>fail 67e302 eb05 b801000000
  83f801 0f85>fail 6631c9 6649 41 66b90200 31c0 ly: 39c0 67e1fb 6685c9 0f85>fail
  b902000100 31c0 lz: 40 67e0fc 83f802 0f85>fail 81f900000100 0f85>fail                    ; loopne, to the count's end
  b902000100 31c0 67e002 eb05 e9>fail 81f901000100 0f85>fail                               ; loopne with ZF: no jump
  b902000100 83c801 67e102 eb05 e9>fail 81f901000100 0f85>fail                             ; loope without ZF: no jump
'''.replace("SELECTOR", selector) + end
# switches as Watcom C writes them
switches = '''
  bd01000000                          ; 1: a switch by Watcom C, its table read through CS, in a loop: no call a round (100,000 would be too deep)
  b9a0860100 31c0 lw: 89cb 83e303 83fb03 0f87>fail 2eff249d<tab> align: tab: <k0><k1><k2><k3>
  k0: 40 e9>nx k1: 40 e9>nx k2: 83c002 e9>nx k3: 40 nx: 49 0f85>lw 3d48e80100 0f85>fail
  bd02000000                          ; 2: a table before its jump, its index bounded at 256 for 2 entries: a routine behind it that only data names
  e9>sw align: ctab: <c0><c1> c0: b001 e9>cd c1: b002 e9>cd sw: b801000000 25ff000000 2eff2485<ctab>
  only: b807000000 c3 ptr: <only> cd: 3c02 0f85>fail ff15<ptr> 83f807 0f85>fail
  bd03000000 b9a0860100 31c0          ; 3: the index times 4 by a shl, as Watcom C without optimisation has it, in the same loop
  rw: 89cb 83e303 83fb03 0f87>fail c1e302 2effa3<stab> align: stab: <s0><s1><s2><s3>
  s0: 40 e9>sn s1: 40 e9>sn s2: 83c002 e9>sn s3: 40 sn: 49 0f85>rw 3d48e80100 0f85>fail
  bd05000000 b9a0860100 31c0          ; 5: the same by a lea into another register, and the index's own changed behind it
  yw: 89cb 83e303 83fb03 0f87>fail 8d149d00000000 31db 2effa2<ytab> align: ytab: <y0><y1><y2><y3>
  y0: 40 e9>yn y1: 40 e9>yn y2: 83c002 e9>yn y3: 40 yn: 49 0f85>yw 3d48e80100 0f85>fail
  bd04000000 b9a0860100 31c0 e9>vw    ; 4: cases 10 to 13; where entry 0 would be is another switch's table, then code
  align: utab: <u0><u1><u2> u0: 40 e9>vn u1: 40 e9>vn u2: 40 e9>vn 9090909090909090 9090
  vtab: <v0><v1><v2><v3> v0: 40 e9>vn v1: 40 e9>vn v2: 83c002 e9>vn v3: 40 e9>vn
  vw: 89cb 83e303 83c30a 83fb0a 0f82>vo 83fb0d 0f87>vo 2eff249d<vtab+-28>
  vo: 89cb 83e301 83fb02 0f87>fail 2eff249d<utab> vn: 49 0f85>vw 3d48e80100 0f85>fail
''' + end
stops = {   # what each writes is no field and no instruction lifted beside the linked one
    "stop-jump": "bd01000000 66c705<L>0f85 31c0 L: 0f84>fail",                                    # je made jne
    "stop-register": "bd01000000 bf<data> b007 a2<L+1> 31c0 L: 8a27 83f85a 0f85>fail c605<L+1>27", # ModRM from a register
    "stop-flags": "bd01000000 bf<data> b8005a0000 c605<L+1>27 L: 3a07 0f85>fail",                 # cmp al made cmp ah
    "stop-div": "bd01000000 b80a000000 31d2 b901000000 bb02000000 c605<L+1>f3 L: f7f1 83f805 0f85>fail",
}
# how many of the timer's interrupts have come when the program first sees one: its own handler counts them
ticks = "bd01000000 b805020000 b308 8cc9 ba<tick> cd31 fb a1<count> 85c0 74f7 b44c cd21 tick: 50 ff05<count> b020 e620 58 cf count: 00000000"
# how many come in three seconds of the clock (int 21h, 2Ch): as many with the quirk as without
rate = """bd01000000 b805020000 b308 8cc9 ba<tick> cd31 fb b42c cd21 88f3 w1: b42c cd21 38de 0f84>w1 31c0 a3<count> b703 next: 88f3
  w2: b42c cd21 38de 0f84>w2 fecf 0f85>next a1<count> b44c cd21 tick: 50 ff05<count> b020 e620 58 cf count: 00000000"""
# a handler that masks the timer (port 21h) on its second tick: no third comes, though more are due together
mask = """bd01000000 b805020000 b308 8cc9 ba<tick> cd31 fb w: a1<count> 85c0 0f84>w b44c cd21
  tick: 50 ff05<count> 833d<count>02 7506 e421 0c01 e621 b020 e620 58 cf count: 00000000"""
cases = " ".join(f"b1{k:02x} e9>after align:" for k in range(32))
for program, text in {"written": source, "switches": switches, "ticks": ticks + end, "rate": rate + end, "mask": mask + end, **{name: text + end for name, text in stops.items()}}.items():
    words = [w for line in text.splitlines() for w in line.split(";")[0].replace("CASES", cases).split()]
    code, labels, refs = bytearray(), {"stack": 0x1000}, []
    for word in words:
        while word:
            if word == "align:":
                code += b"\x90" * (-len(code) % 8); break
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
    assert header + 0xD4 + len(fixups) <= data and len(code) <= 0x1000
    struct.pack_into("<II", image, header + 0xCC, 0, len(fixups))
    image[header + 0xD4:data] = fixups.ljust(data - header - 0xD4, b"\0")
    struct.pack_into("<I", image, header + 0x2C, len(code))
    (out / (program + ".exe")).write_bytes(image + code)
    if "L" in labels: (out / (program + ".at")).write_text(f"at 0x{0x110000 + labels['L']:x}\n")   # (loaded 1 MiB up)
# A program bound to its extender, as DOS/4GW Professional's are: an MZ image of one page, a BW module, the program
stub = bytearray(0x200)
stub[:2] = b"MZ"
struct.pack_into("<2H", stub, 2, 0, 1)
module = bytearray(0x40)
module[:2] = b"BW"
struct.pack_into("<I", module, 0x1C, 0x240)
(out / "bound.exe").write_bytes(stub + module + (out / "jump.exe").read_bytes())
PY

for method in jump fallthrough hook bound made switches written; do
  exe=$out/$method.exe
  tools/build-app.sh "$exe" "$out/$method"
  status=0
  [ $method = written ] && export SW_BLASTER='A220 I7 D1 H5 T6'
  SW_STRICT=1 SW_CLOCK=16667 timeout 30 node web/run-node.mjs "$out/$method/app.wasm" "$exe" || status=$?
  [ "$status" = 42 ] || { echo "$method: got exit $status, expected 42" >&2; exit 1; }
done
tools/build-app.sh "$out/made-empty.exe" "$out/made-empty"
status=0; SW_STRICT=1 SW_CLOCK=16667 timeout 30 node web/run-node.mjs "$out/made-empty/app.wasm" "$out/made-empty.exe" || status=$?
[ "$status" = 1 ] || { echo "made-empty: got exit $status, expected 1" >&2; exit 1; }
echo "DOS: carry flag survives a jump and fall-through into a lifted entry; a routine behind a table is called through a field; a program bound to its extender runs; a row of a picture is drawn by code the program made"
stop() {   # it must trap, not end by itself with what the linked code gives
  tools/build-app.sh "$out/$1.exe" "$out/$1" > "$out/$1.build.log" 2>&1 || { echo "$1: build failed ($out/$1.build.log)"; return 1; }
  SW_STRICT=1 SW_CLOCK=16667 timeout 30 node web/run-node.mjs "$out/$1/app.wasm" "$out/$1.exe" > "$out/$1.log" 2>&1 || true
  grep -qwFf "$out/$1.at" "$out/$1.log" && ! grep -q 'the program ends' "$out/$1.log" || { echo "$1: it did not stop where its code changed ($out/$1.log)"; return 1; }
}
for program in stop-jump stop-register stop-flags stop-div made-stop; do stop $program & done
for job in $(jobs -p); do wait "$job"; done
echo "DOS: code written into what was not lifted stops the app (4 programs), and so does code the program made with an instruction that is not known"
echo "DOS: written code (a count, a ModRM byte, a field through a register), spaced cases, popfd, a based stack, VESA, an SB16, a file read then written"
mkdir -p "$out/ticks"
cat > "$out/ticks/recipe.toml" <<'T'
schema = 1
name = "ticks"
from = "base/dos:1"
[[input]]
id = "exe"
file = "ticks.exe"
unpinned = "tests/dos.sh makes it"
[[extract]]
kind = "file"
input = "exe"
[run]
exe = 'C:\TICKS\TICKS.EXE'
[quirks]
ticks_at_once = 5
T
run() { status=0; SW_STRICT=1 SW_CLOCK=16667 timeout 60 node web/run-node.mjs "$out/$1/app.wasm" "$out/$2.exe" || status=$?; }
for n in 1 5; do
  r=$([ $n = 5 ] && echo "$out/ticks/recipe.toml" || true)
  for p in ticks rate; do RECIPE=$r tools/build-app.sh "$out/$p.exe" "$out/$p$n"; done
  run "ticks$n" ticks   # (its exit status is how many it saw at first)
  [ "$status" = $n ] || { echo "ticks: $status of the timer's interrupts at once, expected $n" >&2; exit 1; }
  run "rate$n" rate     # 18.2 a second for 3 seconds are 54 or 55; the first and the last group may be cut
  [ "$status" -ge $((54 - n)) ] && [ "$status" -le $((55 + n)) ] || { echo "rate: $status of the timer's interrupts in 3 seconds, $n at once: expected 54 or 55, give or take $n" >&2; exit 1; }
done
RECIPE=$out/ticks/recipe.toml tools/build-app.sh "$out/mask.exe" "$out/mask5"
run mask5 mask
[ "$status" = 2 ] || { echo "mask: $status of the timer's interrupts, expected 2: masked on the second of five" >&2; exit 1; }
echo "DOS: the timer's interrupts come one at a time, and five together with the quirk ticks_at_once = 5, as many in a second"
