#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// unpklite.mjs <in.exe> <out.exe>: undoes PKLITE's compression of a real-mode MZ program by running its own
// decompressor, the stub at the program's entry, on a small 8086 of ours (only the instructions such stubs use), as
// DOS would load it, until it jumps to the program. Twice, at two load segments: the words that differ by the
// segments' difference are the program's relocations. The result is an MZ the lifter reads (docs/arena.md).
import fs from 'node:fs';
const [inp, out] = process.argv.slice(2);
if (!inp || !out) { console.error('usage: unpklite.mjs <in.exe> <out.exe>'); process.exit(2); }
const file = fs.readFileSync(inp);
const H = (i) => file.readUInt16LE(i * 2);
if (H(0) !== 0x5a4d) throw new Error('not an MZ program');
const hdr = H(4) * 16, size = (H(2) ? (H(2) - 1) * 512 + H(1) : H(2) * 512) - hdr;
const img = file.subarray(hdr, hdr + size);

function run(psp) {
  const m = new Uint8Array(0x110000), load = psp + 0x10;
  m.set(img, load * 16);
  for (let i = 0; i < H(3); i++) {   // the stub's own relocations, as DOS applies them
    const e = H(12) + i * 4, a = load * 16 + file.readUInt16LE(e + 2) * 16 + file.readUInt16LE(e);
    const v = (m[a] | m[a + 1] << 8) + load; m[a] = v & 0xff; m[a + 1] = v >> 8 & 0xff;
  }
  // the PSP: int 20h, the top of memory
  m[psp * 16] = 0xcd; m[psp * 16 + 1] = 0x20; m[psp * 16 + 2] = 0x00; m[psp * 16 + 3] = 0xa0;
  const r = new Uint16Array(8); // ax cx dx bx sp bp si di
  const s = new Uint16Array(4); // es cs ss ds
  s[0] = s[3] = psp; s[1] = (H(11) + load) & 0xffff; s[2] = (H(7) + load) & 0xffff; r[4] = H(8);
  let ip = H(10), cf = 0, zf = 0, sf = 0, of = 0, df = 0, retfs = 0, firstHigh = 0, low = 0, steps = 0;
  const lin = (sg, o) => ((sg << 4) + (o & 0xffff)) & 0xfffff;
  const rd8 = (a) => m[a], rd16 = (a) => m[a] | m[(a + 1) & 0xfffff] << 8;
  const wr8 = (a, v) => { m[a] = v; if (a > low && a < (firstHigh || 0xa0000)) low = a; };
  const wr16 = (a, v) => { wr8(a, v & 0xff); wr8((a + 1) & 0xfffff, v >> 8 & 0xff); };
  const fetch8 = () => { const v = m[lin(s[1], ip)]; ip = (ip + 1) & 0xffff; return v; };
  const fetch16 = () => { const v = fetch8(); return v | fetch8() << 8; };
  const r8 = (i) => i < 4 ? r[i] & 0xff : r[i - 4] >> 8;
  const w8 = (i, v) => { v &= 0xff; if (i < 4) r[i] = r[i] & 0xff00 | v; else r[i - 4] = r[i - 4] & 0xff | v << 8; };
  const push = (v) => { r[4] -= 2; wr16(lin(s[2], r[4]), v); };
  const pop = () => { const v = rd16(lin(s[2], r[4])); r[4] += 2; return v; };
  let seg = -1;
  function modrm() {
    const b = fetch8(), mod = b >> 6, reg = b >> 3 & 7, rm = b & 7;
    if (mod === 3) return { reg, rm, isReg: true };
    let o = 0, ds = 3;
    switch (rm) { case 0: o = r[3] + r[6]; break; case 1: o = r[3] + r[7]; break; case 2: o = r[5] + r[6]; ds = 2; break; case 3: o = r[5] + r[7]; ds = 2; break;
      case 4: o = r[6]; break; case 5: o = r[7]; break; case 6: if (mod === 0) o = fetch16(); else { o = r[5]; ds = 2; } break; case 7: o = r[3]; break; }
    if (mod === 1) { const d = fetch8(); o += d > 127 ? d - 256 : d; } else if (mod === 2) o += fetch16();
    o &= 0xffff;
    return { reg, rm, isReg: false, off: o, a: lin(seg >= 0 ? s[seg] : s[ds], o) };
  }
  const get16 = (e) => e.isReg ? r[e.rm] : rd16(e.a), set16 = (e, v) => e.isReg ? (r[e.rm] = v) : wr16(e.a, v & 0xffff);
  const get8 = (e) => e.isReg ? r8(e.rm) : rd8(e.a), set8 = (e, v) => e.isReg ? w8(e.rm, v) : wr8(e.a, v & 0xff);
  function szf(v, bits) { const mask = bits === 8 ? 0xff : 0xffff; v &= mask; zf = +(v === 0); sf = +(v >> (bits - 1) & 1); return v; }
  function alu(op, a, b, bits) {   // add or adc sbb and sub xor cmp
    const mask = bits === 8 ? 0xff : 0xffff, top = bits === 8 ? 0x80 : 0x8000; let v;
    switch (op) {
      case 0: v = a + b; cf = +(v > mask); of = +(((a ^ v) & (b ^ v) & top) !== 0); break;
      case 2: v = a + b + cf; cf = +(v > mask); of = +(((a ^ v) & (b ^ v) & top) !== 0); break;
      case 3: v = a - b - cf; cf = +(v < 0); of = +(((a ^ b) & (a ^ v) & top) !== 0); break;
      case 5: case 7: v = a - b; cf = +(v < 0); of = +(((a ^ b) & (a ^ v) & top) !== 0); break;
      case 1: v = a | b; cf = of = 0; break; case 4: v = a & b; cf = of = 0; break; case 6: v = a ^ b; cf = of = 0; break;
    }
    return szf(v, bits);
  }
  function shift(op, v, n, bits) {
    const mask = bits === 8 ? 0xff : 0xffff;
    for (let i = 0; i < n; i++) switch (op) {
      case 0: cf = v >> (bits - 1) & 1; v = (v << 1 | cf) & mask; break;            // rol
      case 1: cf = v & 1; v = v >> 1 | cf << (bits - 1); break;                       // ror
      case 2: { const c = v >> (bits - 1) & 1; v = (v << 1 | cf) & mask; cf = c; break; }   // rcl
      case 3: { const c = v & 1; v = v >> 1 | cf << (bits - 1); cf = c; break; }     // rcr
      case 4: case 6: cf = v >> (bits - 1) & 1; v = v << 1 & mask; break;            // shl
      case 5: cf = v & 1; v >>= 1; break;                                             // shr
      case 7: cf = v & 1; v = (v >> 1) | (v & (1 << (bits - 1))); break;              // sar
    }
    if (n && op >= 4) szf(v, bits);
    return v;
  }
  const cond = (c) => { switch (c >> 1) { case 0: return of; case 1: return cf; case 2: return zf; case 3: return cf | zf; case 4: return sf; case 6: return +(sf !== of); case 7: return zf | +(sf !== of); default: return 0; } };
  for (;;) {
    if (++steps > 2e9) throw new Error('the stub does not finish');
    seg = -1; let rep = 0, op = fetch8();
    for (;;) { if (op === 0x26 || op === 0x2e || op === 0x36 || op === 0x3e) { seg = op >> 3 & 3; op = fetch8(); } else if (op === 0xf3 || op === 0xf2) { rep = op; op = fetch8(); } else break; }
    const sd = seg >= 0 ? seg : 3;
    if (op < 0x40 && (op & 7) < 6 && (op & 0xc7) !== 0x06 ) {   // the ALU's eight: r/m,r  r,r/m  al,imm  ax,imm
      const k = op >> 3, form = op & 7;
      if (form === 4) { const v = alu(k, r[0] & 0xff, fetch8(), 8); if (k !== 7) w8(0, v); continue; }
      if (form === 5) { const v = alu(k, r[0], fetch16(), 16); if (k !== 7) r[0] = v; continue; }
      const e = modrm(), bits = form & 1 ? 16 : 8;
      if (bits === 16) { const a = form & 2 ? r[e.reg] : get16(e), b = form & 2 ? get16(e) : r[e.reg]; const v = alu(k, a, b, 16); if (k !== 7) form & 2 ? (r[e.reg] = v) : set16(e, v); }
      else { const a = form & 2 ? r8(e.reg) : get8(e), b = form & 2 ? get8(e) : r8(e.reg); const v = alu(k, a, b, 8); if (k !== 7) form & 2 ? w8(e.reg, v) : set8(e, v); }
      continue;
    }
    if ((op & 0xe7) === 0x06) { push(s[op >> 3 & 3]); continue; }                       // push sreg
    if ((op & 0xe7) === 0x07) { s[op >> 3 & 3] = pop(); continue; }                      // pop sreg
    if (op >= 0x40 && op < 0x50) { const i = op & 7, c = cf; r[i] = alu(op < 0x48 ? 0 : 5, r[i], 1, 16); cf = c; continue; }
    if (op >= 0x50 && op < 0x58) { const v = op === 0x54 ? r[4] : r[op & 7]; push(v); continue; }
    if (op >= 0x58 && op < 0x60) { r[op & 7] = pop(); continue; }
    if (op >= 0x70 && op < 0x80) { const d = fetch8(); if (cond(op & 0xe) ^ (op & 1)) ip = (ip + (d > 127 ? d - 256 : d)) & 0xffff; continue; }
    if (op >= 0x90 && op < 0x98) { const i = op & 7, t = r[0]; r[0] = r[i]; r[i] = t; continue; }
    if (op >= 0xb0 && op < 0xb8) { w8(op & 7, fetch8()); continue; }
    if (op >= 0xb8 && op < 0xc0) { r[op & 7] = fetch16(); continue; }
    switch (op) {
      case 0x80: case 0x82: { const e = modrm(), v = alu(e.reg, get8(e), fetch8(), 8); if (e.reg !== 7) set8(e, v); continue; }
      case 0x81: { const e = modrm(), v = alu(e.reg, get16(e), fetch16(), 16); if (e.reg !== 7) set16(e, v); continue; }
      case 0x83: { const e = modrm(), b = fetch8(), v = alu(e.reg, get16(e), (b > 127 ? b - 256 : b) & 0xffff, 16); if (e.reg !== 7) set16(e, v); continue; }
      case 0x84: { const e = modrm(); alu(4, get8(e), r8(e.reg), 8); continue; }
      case 0x85: { const e = modrm(); alu(4, get16(e), r[e.reg], 16); continue; }
      case 0x86: { const e = modrm(), t = get8(e); set8(e, r8(e.reg)); w8(e.reg, t); continue; }
      case 0x87: { const e = modrm(), t = get16(e); set16(e, r[e.reg]); r[e.reg] = t; continue; }
      case 0x88: { const e = modrm(); set8(e, r8(e.reg)); continue; }
      case 0x89: { const e = modrm(); set16(e, r[e.reg]); continue; }
      case 0x8a: { const e = modrm(); w8(e.reg, get8(e)); continue; }
      case 0x8b: { const e = modrm(); r[e.reg] = get16(e); continue; }
      case 0x8c: { const e = modrm(); set16(e, s[e.reg & 3]); continue; }
      case 0x8d: { const e = modrm(); r[e.reg] = e.off; continue; }
      case 0x8e: { const e = modrm(); s[e.reg & 3] = get16(e); continue; }
      case 0x90: continue;
      case 0xa4: case 0xa5: case 0xaa: case 0xab: case 0xac: case 0xad: {
        const w = op & 1 ? 2 : 1, st = df ? -w : w;
        let n = rep ? r[1] : 1;
        while (n--) {
          if (op <= 0xa5) { if (w === 2) wr16(lin(s[0], r[7]), rd16(lin(s[sd], r[6]))); else wr8(lin(s[0], r[7]), rd8(lin(s[sd], r[6]))); r[6] += st; r[7] += st; }
          else if (op <= 0xab) { if (w === 2) wr16(lin(s[0], r[7]), r[0]); else wr8(lin(s[0], r[7]), r[0] & 0xff); r[7] += st; }
          else { if (w === 2) r[0] = rd16(lin(s[sd], r[6])); else w8(0, rd8(lin(s[sd], r[6]))); r[6] += st; }
        }
        if (rep) r[1] = 0;
        continue;
      }
      case 0xc3: ip = pop(); continue;
      case 0xcb: case 0xca: {
        const n = op === 0xca ? fetch16() : 0; ip = pop(); s[1] = pop(); r[4] += n; retfs++;
        const t = lin(s[1], ip);
        if (retfs === 1) firstHigh = t;
        else if (t < firstHigh) return { m, load, cs: s[1], ip, ss: s[2], sp: r[4], low };
        continue;
      }
      case 0xcd: { const n = fetch8(); throw new Error(`the stub calls int ${n.toString(16)}h (ah ${(r[0] >> 8).toString(16)}): not enough memory?`); }
      case 0xd0: case 0xd1: case 0xd2: case 0xd3: {
        const e = modrm(), n = op & 2 ? r[1] & 0x1f : 1;
        if (op & 1) set16(e, shift(e.reg, get16(e), n, 16)); else set8(e, shift(e.reg, get8(e), n, 8)); continue;
      }
      case 0xe2: { const d = fetch8(); r[1]--; if (r[1]) ip = (ip + (d > 127 ? d - 256 : d)) & 0xffff; continue; }
      case 0xe8: { const d = fetch16(); push(ip); ip = (ip + d) & 0xffff; continue; }
      case 0xe9: { const d = fetch16(); ip = (ip + d) & 0xffff; continue; }
      case 0xea: { const o = fetch16(); s[1] = fetch16(); ip = o; continue; }
      case 0xeb: { const d = fetch8(); ip = (ip + (d > 127 ? d - 256 : d)) & 0xffff; continue; }
      case 0xf8: cf = 0; continue; case 0xf9: cf = 1; continue; case 0xf5: cf ^= 1; continue;
      case 0xfa: case 0xfb: continue;
      case 0xfc: df = 0; continue; case 0xfd: df = 1; continue;
      case 0xfe: { const e = modrm(), c = cf; set8(e, alu(e.reg ? 5 : 0, get8(e), 1, 8)); cf = c; continue; }
      case 0xff: { const e = modrm(); if (e.reg < 2) { const c = cf; set16(e, alu(e.reg ? 5 : 0, get16(e), 1, 16)); cf = c; continue; } if (e.reg === 6) { push(get16(e)); continue; } break; }
      case 0xf7: case 0xf6: { const e = modrm(); if (e.reg === 0) { if (op & 1) alu(4, get16(e), fetch16(), 16); else alu(4, get8(e), fetch8(), 8); continue; }
        if (e.reg === 2) { op & 1 ? set16(e, ~get16(e)) : set8(e, ~get8(e)); continue; } if (e.reg === 3) { op & 1 ? set16(e, alu(5, 0, get16(e), 16)) : set8(e, alu(5, 0, get8(e), 8)); continue; } break; }
    }
    throw new Error(`opcode ${op.toString(16)} at ${s[1].toString(16)}:${((ip - 1) & 0xffff).toString(16)} is not one a decompressor uses`);
  }
}
const A = run(0x0100), B = run(0x0200), d = B.load - A.load;
if (A.cs - A.load !== B.cs - B.load || A.ip !== B.ip) throw new Error('the two runs enter the program differently');
const base = A.load * 16, end = Math.max(A.low, B.low - d * 16) + 1, n = end - base;
const relocs = [];
for (let o = 0; o + 1 < n; o++) {
  const a = A.m[base + o] | A.m[base + o + 1] << 8, b = B.m[B.load * 16 + o] | B.m[B.load * 16 + o + 1] << 8;
  if (a !== b) { if (((b - a) & 0xffff) !== d) throw new Error(`the runs differ at ${o.toString(16)} by ${((b - a) & 0xffff).toString(16)}`); relocs.push(o); o++; }
}
const hdrParas = Math.ceil((0x20 + relocs.length * 4) / 16), total = hdrParas * 16 + n;
const o = Buffer.alloc(total);
// the memory the packed program asked for, less what its image now takes
const askParas = Math.ceil(size / 16) + H(5), minalloc = Math.max(0, askParas - Math.ceil(n / 16));
[0x5a4d, total % 512, Math.ceil(total / 512), relocs.length, hdrParas, minalloc, 0xffff, (A.ss - A.load) & 0xffff, A.sp, 0, A.ip, (A.cs - A.load) & 0xffff, 0x20, 0]
  .forEach((v, i) => o.writeUInt16LE(v & 0xffff, i * 2));
relocs.forEach((r, i) => { o.writeUInt16LE(r & 0xf, 0x20 + i * 4); o.writeUInt16LE(r >> 4, 0x22 + i * 4); });
Buffer.from(A.m.subarray(base, end)).copy(o, hdrParas * 16);
// the relocated words, as they are in a program on disk: less the load segment of run A
for (const r of relocs) { const at = hdrParas * 16 + r; o.writeUInt16LE((o.readUInt16LE(at) - A.load) & 0xffff, at); }
fs.writeFileSync(out, o);
console.log(`${out}: ${n} bytes of program, ${relocs.length} relocations, entry ${((A.cs - A.load) & 0xffff).toString(16)}:${A.ip.toString(16)}, stack ${((A.ss - A.load) & 0xffff).toString(16)}:${A.sp.toString(16)}`);
