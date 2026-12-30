// SPDX-License-Identifier: GPL-2.0-or-later
// What a raytracing pipeline is made of, as rt/d3d12_cmd.h's GPU_R_RAYS_PIPELINE has it, and as one run of bytes that says all a
// compute shader made of it depends on: the parts, the shader each record of the shader tables names, and the libraries.
// Its digest (packedDigest) is the name of that shader (rays-pipeline.js asks for it, tools/shader-prep.mjs makes it: rays-join.js).
// An app that compiles its libraries as it runs gets other bytes each time: dxcompiler gives the numbers in the names of
// a function's values ("FMad", "FMad21") in no order of its own (Metro Exodus). So the digest is of all but those names.
import { sha256 } from '../sha256.mjs';
// (the constant buffer with how many rays there are is c0 of a space no app has here; threads of a group, each way)
export const SIZE_SPACE = 8, SIZE_BINDING = 800, THREADS = 8;
const MAGIC = 'PISCORAY', up = (n) => Math.ceil(n / 4) * 4;

// the text's lines (words separated by tabs): library, shader, hit, local, depth, as the header says; and of the tables:
// raygen <index>, miss <index or ->..., hits <index or ->...
export function parseState(text) {
  const s = { libraries: [], names: [], locals: new Map(), depth: 1, raygen: -1, miss: [], hits: [] }, none = (x) => (x === '-' ? '' : x), list = (a) => a.filter(Boolean).map((x) => (x === '-' ? null : +x));
  for (const line of text.split('\n')) {
    const [what, ...a] = line.split('\t');
    if (what === 'library') s.libraries.push({ bytes: +a[0] });
    else if (what === 'shader') s.names[+a[0]] = { kind: 'shader', name: a[1], library: +a[2], entry: a[3] };
    else if (what === 'hit') s.names[+a[0]] = { kind: 'hit', name: a[1], any: none(a[2]), closest: none(a[3]), box: none(a[4]) };
    else if (what === 'local') s.locals.set(a[1], +a[0]);
    else if (what === 'depth') s.depth = +a[0];
    else if (what === 'raygen') s.raygen = +a[0];
    else if (what === 'miss') s.miss = list(a);
    else if (what === 'hits') s.hits = list(a);
  }
  return s;
}

// "PISCORAY", bytes in all, bytes of the text, the text, the libraries (each padded to 4). (Which root signature is whose is the
// back end's to know, and its number another one each run: not of the shader)
export function pack(text, tables, libraries) {
  const t = new TextEncoder().encode(text.split('\n').filter((l) => l && !l.startsWith('local\t')).join('\n') + '\n' + tables), n = 16 + up(t.length) + libraries.reduce((a, l) => a + up(l.length), 0), b = new Uint8Array(n), dv = new DataView(b.buffer);
  b.set(new TextEncoder().encode(MAGIC)); dv.setUint32(8, n, true); dv.setUint32(12, t.length, true); b.set(t, 16);
  let at = 16 + up(t.length); for (const l of libraries) { b.set(l, at); at += up(l.length); } return b;
}
export function unpack(b) {
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength), n = dv.getUint32(12, true), text = new TextDecoder().decode(b.slice(16, 16 + n)), libraries = [];
  let at = 16 + up(n); for (const { bytes } of parseState(text).libraries) { libraries.push(b.subarray(at, at + bytes)); at += up(bytes); } return { text, libraries };
}
// what of a DXIL library its digest is of: [from, to] in bytes, without the value names of its functions (LLVM's
// VALUE_SYMTAB blocks within FUNCTION blocks), the lengths they change, and the parts that are hashes of the rest
const SKIPPED = new Set(['HASH', 'ILDB', 'ILDN', 'STAT', 'PRIV', 'SRCI', 'PDBI']), FUNCTION = 12, MODULE = 8, NAMES = 14, INFO = 0;
function kept(b) {
  const dv = new DataView(b.buffer, b.byteOffset, b.byteLength), u = (o) => dv.getUint32(o, true), out = [];
  for (let k = 0; k < u(28); k++) {
    const o = u(32 + 4 * k), tag = String.fromCharCode(...b.subarray(o, o + 4)), n = u(o + 4); if (SKIPPED.has(tag)) continue;
    if (tag !== 'DXIL') { out.push([o + 8, o + 8 + n]); continue; }
    const start = o + 16 + u(o + 24), end = start + u(o + 28); out.push([o + 8, o + 12]); let from = start, at = (start + 4) * 8; const infos = new Map();
    const read = (w) => { let v = 0; for (let got = 0; got < w;) { const x = at & 7, t = Math.min(8 - x, w - got); v += ((b[at >> 3] >> x) & ((1 << t) - 1)) * 2 ** got; got += t; at += t; } if (at > end * 8) throw new Error('a DXIL library that ends early'); return v; };
    const vbr = (w) => { let v = 0, s = 1; for (;;) { const x = read(w), h = 2 ** (w - 1); v += (x % h) * s; if (x < h) return v; s *= h; } }, align = () => { at = Math.ceil(at / 32) * 32; };
    const define = () => { const l = []; for (let m = vbr(5); m > 0; m--) { if (read(1)) l.push(['is', vbr(8)]); else { const e = read(3); l.push(e === 1 ? ['fixed', vbr(5)] : e === 2 ? ['vbr', vbr(5)] : [{ 3: 'array', 4: 'char', 5: 'blob' }[e]]); } } return l; };
    const one = ([how, w]) => (how === 'is' ? w : how === 'fixed' ? (w ? read(w) : 0) : how === 'vbr' ? (w ? vbr(w) : 0) : read(6));
    const block = (id, width) => {
      const forms = [...(infos.get(id) ?? [])]; let set = 0;
      while (at < end * 8) {
        const x = read(width);
        if (x === 0) { align(); return; }
        if (x === 1) {
          const inner = vbr(8), w = vbr(4); align(); const len = at / 8, words = read(32); out.push([from, len]); from = len + 4;
          if (id === FUNCTION && inner === NAMES) { at += 32 * words; from = at / 8; } else if ([MODULE, FUNCTION, INFO].includes(inner)) block(inner, w); else at += 32 * words;
        } else if (x === 2) { const f = define(); if (id === INFO) infos.set(set, [...(infos.get(set) ?? []), f]); else forms.push(f); }
        else if (x === 3) { const code = vbr(6), ops = Array.from({ length: vbr(6) }, () => vbr(6)); if (id === INFO && code === 1) set = ops[0]; }
        else {
          const f = forms[x - 4]; if (!f) throw new Error('a DXIL library with a record of no known form');
          for (let k2 = 0; k2 < f.length; k2++) { if (f[k2][0] === 'array') { for (let m = vbr(6); m > 0; m--) one(f[k2 + 1]); break; } if (f[k2][0] === 'blob') { const m = vbr(6); align(); at += 8 * m; align(); } else one(f[k2]); }
        }
      }
    };
    block(-1, 2); out.push([from, end]);
  }
  return out;
}
export function packedDigest(b) {
  const { text, libraries } = unpack(b), runs = [new TextEncoder().encode(text.replace(/^library\t.*$/gm, 'library'))];
  for (const l of libraries) { let ranges; try { ranges = kept(l); } catch { ranges = [[0, l.length]]; } for (const [from, to] of ranges) runs.push(l.subarray(from, to)); }
  const all = new Uint8Array(runs.reduce((a, x) => a + x.length, 0)); let at = 0; for (const x of runs) { all.set(x, at); at += x.length; } return sha256(all).slice(0, 32);
}
export const isPacked = (b) => b.length > 16 && MAGIC.split('').every((c, k) => b[k] === c.charCodeAt(0));
export const packedMagic = MAGIC;
