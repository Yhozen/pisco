# SPDX-License-Identifier: GPL-2.0-or-later
# census-atari8.py <cartridge>: what an Atari 8-bit 16 KB cartridge ($8000-$BFFF) uses, without running it (docs/montezumas-revenge.md,
# E0): its start and init addresses, the code reached from them (direct jumps, calls and branches; tables are not
# followed), its calls into the OS's ROM, the chips and the OS's shadow registers it names, undocumented opcodes and
# decimal mode. Run it with python3 -I.
import sys, collections
rom = open(sys.argv[1], "rb").read(); base = 0x8000
rd = lambda a: rom[a - base] if base <= a < base + len(rom) else None
w = lambda a: rd(a) | rd(a + 1) << 8
start, flags, init = w(0xBFFA), rd(0xBFFD), w(0xBFFE)
# documented opcodes and their sizes, as crates/lifter/src/atari2600.rs's op() has them
SZ = {"imp": 1, "acc": 1, "imm": 2, "zp": 2, "zpx": 2, "zpy": 2, "izx": 2, "izy": 2, "rel": 2, "abs": 3, "abx": 3, "aby": 3, "ind": 3}
modes, doc = {o: 1 for o in range(256)}, set()
def put(o, m): modes[o] = SZ[m]; doc.add(o)
for hi in (0x00, 0x20, 0x40, 0x60, 0xA0, 0xC0, 0xE0, 0x80):   # ORA AND EOR ADC LDA CMP SBC, STA
    for lo, m in ((0x09, "imm"), (0x05, "zp"), (0x15, "zpx"), (0x0D, "abs"), (0x1D, "abx"), (0x19, "aby"), (0x01, "izx"), (0x11, "izy")):
        if not (hi == 0x80 and lo == 0x09): put(hi | lo, m)
for hi in (0x00, 0x20, 0x40, 0x60, 0xC0, 0xE0):                # ASL ROL LSR ROR DEC INC
    for lo, m in ((0x0A, "acc"), (0x06, "zp"), (0x16, "zpx"), (0x0E, "abs"), (0x1E, "abx")):
        if not (hi >= 0xC0 and lo == 0x0A): put(hi | lo, m)
for o, m in {0x00: "imp", 0x20: "abs", 0x40: "imp", 0x60: "imp", 0x4C: "abs", 0x6C: "ind", 0x24: "zp", 0x2C: "abs",
             0xE0: "imm", 0xE4: "zp", 0xEC: "abs", 0xC0: "imm", 0xC4: "zp", 0xCC: "abs",
             0xA2: "imm", 0xA6: "zp", 0xB6: "zpy", 0xAE: "abs", 0xBE: "aby", 0xA0: "imm", 0xA4: "zp", 0xB4: "zpx", 0xAC: "abs", 0xBC: "abx",
             0x86: "zp", 0x96: "zpy", 0x8E: "abs", 0x84: "zp", 0x94: "zpx", 0x8C: "abs"}.items(): put(o, m)
for o in (0x10, 0x30, 0x50, 0x70, 0x90, 0xB0, 0xD0, 0xF0): put(o, "rel")
for o in (0x08, 0x28, 0x48, 0x68, 0x18, 0x38, 0x58, 0x78, 0xB8, 0xD8, 0xF8, 0x88, 0xCA, 0xC8, 0xE8, 0xAA, 0xA8, 0xBA, 0x8A, 0x9A, 0x98, 0xEA): put(o, "imp")
assert len(doc) == 151, len(doc)
seen, todo, jsr, absrefs, ill, dec = set(), [start, init], collections.Counter(), collections.Counter(), collections.Counter(), 0
while todo:
    pc = todo.pop()
    while pc is not None and rd(pc) is not None and pc not in seen:
        seen.add(pc); op = rd(pc); n = modes[op]
        if op not in doc: ill[op] += 1
        if op == 0xF8: dec += 1
        if n == 3 and rd(pc + 2) is not None:
            t = w(pc + 1)
            if op == 0x20: jsr[t] += 1
            elif op not in (0x4C, 0x6C): absrefs[t] += 1
        if op in (0x4C,): t = w(pc + 1); todo.append(t); break
        if op == 0x20: todo.append(w(pc + 1))
        if op in (0x60, 0x40, 0x6C, 0x00): break
        if (op & 0x1F) == 0x10: off = rd(pc + 1); todo.append((pc + 2 + (off - 256 if off > 127 else off)) & 0xFFFF)
        pc += n
os_names = {0xE45C: "SETVBV", 0xE45F: "SYSVBV", 0xE462: "XITVBV", 0xE456: "CIOV", 0xE459: "SIOV", 0xE474: "WARMSV", 0xE477: "COLDSV", 0xE453: "DSKINV"}
shadow = {0x22F: "SDMCTL", 0x230: "SDLSTL", 0x231: "SDLSTH", 0x222: "VVBLKI", 0x224: "VVBLKD", 0x200: "VDSLST", 0x26F: "GPRIOR", 0x2C0: "PCOLR0", 0x2C4: "COLOR0", 0x2C8: "COLOR4", 0x2F4: "CHBAS", 0x278: "STICK0", 0x284: "STRIG0", 0x14: "RTCLOK", 0x2FC: "CH"}
chips = collections.Counter()
for t, k in absrefs.items():
    for lo, hi, name in ((0xD000, 0xD0FF, "GTIA"), (0xD200, 0xD2FF, "POKEY"), (0xD300, 0xD3FF, "PIA"), (0xD400, 0xD4FF, "ANTIC"), (0xD800, 0xFFFF, "OS ROM")):
        if lo <= t <= hi: chips[name] += k
print(f"cartridge: {len(rom)} bytes; start ${start:04X}, init ${init:04X}, flags ${flags:02X} (bit 2: run it; bit 7: diagnostic)")
print(f"code reached from start and init: {len(seen)} instruction starts ({100*len(seen)/len(rom):.0f} % of the bytes as first bytes)")
print("calls into the OS:", {os_names.get(t, f"${t:04X}"): k for t, k in jsr.items() if t >= 0xC000} or "none")
print("absolute references by chip:", dict(chips))
print("OS shadow registers used:", sorted({shadow[t] for t in absrefs if t in shadow}))
print("undocumented opcodes:", {f"${o:02X}": k for o, k in ill.items()} or "none", "| SED (decimal mode):", dec)
