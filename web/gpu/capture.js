// SPDX-License-Identifier: GPL-2.0-or-later
// A capture of the GPU ring (SW_GPU_CAPTURE=<a folder under out/>): the records of some frames and the guest bytes
// they read, so that the frames can be drawn again without the app (tools/gpu-replay.mjs: the null back end in Node,
// or the page's on SwiftShader or the machine's GPU). Both hosts write one: Node's supervisor (web/run-node.mjs) and
// the page (web/browser/main.js, through tools/serve.mjs). A capture holds the app's data (its vertices, textures,
// shaders): it stays under out/, and never goes into a commit, an issue or a web service.
//
// The window: the frames after the `from`-th present (SW_GPU_CAPTURE_FROM, default 0: from the first record), for
// `frames` presents (SW_GPU_CAPTURE_FRAMES, default 1); or, with SW_GPU_CAPTURE_AT=<name>, the frames after a
// session's shot of that name (the GPU_R_MARK "shot <name>" a `shot` step puts after its frame's present), for a
// moment a count of presents does not find twice. In it every record is kept, and before each the guest pages
// it reads (tables, the buffers they name, vertex and index buffers, root views, indirect arguments, copies'
// sources, textures with backing) that differ from what the capture has of those pages.
// Before the window (the prologue) only what makes and fills objects is kept: resources, root signatures, pipeline
// states, the explicit records' shaders, samplers and pipelines, texture and buffer writes, and of the command lists
// the copies, resolves, mip chains, blits and clears, each as a list of its own (with the guest bytes a copy from a
// buffer reads). Kept work is let go once what it wrote is written again whole, or its resource is destroyed, unless
// kept work after it reads what it wrote. Not kept: what draws and dispatches wrote before the window (a target drawn
// then and only read in the window has its last clear, or nothing), and what the GPU wrote to a buffer the app cannot
// read (GPU_RESOURCE_WRITE_ONLY) other than by a copy.
//
// gpu.cap: "PISCOGPU", u32 version, then entries [u32 kind][u32 bytes][payload, padded to 4 bytes]:
//   KIND.RECORD  u32 op, then the record's payload (the ring's record without its 8-byte header)
//   KIND.BYTES   u32 guest address lo, hi, then bytes to put there
//   KIND.WINDOW  u32 the presents before it: the window's records follow
// capture.json: the host, the guest's width, the window, the memory a replay needs, counts.
import { GPU } from './cmd.gen.js';
import { Guest } from './ring.js';
import { elementBytes, bufferClear } from './dxbc2wgsl.js';
import { viewFrom } from './view-shape.js';
import { parseRootSignature } from './backend.js';

export const KIND = { RECORD: 1, BYTES: 2, WINDOW: 3 };
export const MAGIC = 'PISCOGPU', VERSION = 1;
const PAGE = 4096, CHUNK = 65536;   // (the pages compared; a buffer's parts the prologue follows)
const u64 = (lo, hi) => hi * 4294967296 + lo;

// a DXGI format's texel block: its side (4 for the block-compressed formats BC1 to BC7) and its bytes
export function dxgiBlock(f) {
  if ((f >= 70 && f <= 84) || (f >= 94 && f <= 99)) return [4, f <= 72 || (f >= 79 && f <= 81) ? 8 : 16];
  return [1, f >= 1 && f <= 4 ? 16 : f >= 5 && f <= 8 ? 12 : f >= 9 && f <= 22 ? 8 : (f >= 48 && f <= 59) || f === 85 || f === 86 || f === 115 ? 2 : f >= 60 && f <= 65 ? 1 : 4];
}
// the bytes of a texture's backing, laid out as backend.js titleLayout lays it out
export function textureBytes(r) {
  const [bl, bpe] = dxgiBlock(r.format); let off = 0;
  for (let layer = 0; layer < (r.dim === 3 ? 1 : r.depth || 1); layer++) for (let mip = 0; mip < (r.mips || 1); mip++) {
    const w = Math.max(1, r.width >> mip), h = Math.max(1, r.height >> mip), d = r.dim === 3 ? Math.max(1, r.depth >> mip) : 1;
    off = Math.ceil(off / 512) * 512 + Math.ceil(Math.ceil(w / bl) * bpe / 256) * 256 * Math.ceil(h / bl) * d;
  }
  return off;
}
// an entry of gpu.cap
export function entry(kind, words, bytes = null) {
  const n = 4 * words.length + (bytes ? bytes.length : 0), b = new Uint8Array(8 + n + ((4 - n % 4) % 4)), dv = new DataView(b.buffer);
  dv.setUint32(0, kind, true); dv.setUint32(4, n, true);
  words.forEach((w, i) => dv.setUint32(8 + 4 * i, w >>> 0, true));
  if (bytes) b.set(bytes, 8 + 4 * words.length);
  return b;
}
// gpu.cap's entries, in order: { kind, op, body (the record's payload), at (guest address), bytes }
export function* entries(data) {
  const dv = new DataView(data.buffer, data.byteOffset, data.byteLength);
  if (new TextDecoder().decode(data.subarray(0, 8)) !== MAGIC) throw new Error('not a GPU capture (gpu.cap)');
  if (dv.getUint32(8, true) !== VERSION) throw new Error(`a GPU capture of version ${dv.getUint32(8, true)}; this reads ${VERSION}`);
  for (let i = 12; i + 8 <= data.length;) {
    const kind = dv.getUint32(i, true), n = dv.getUint32(i + 4, true), p = i + 8;
    i = p + n + ((4 - n % 4) % 4);
    if (kind === KIND.RECORD) yield { kind, op: dv.getUint32(p, true), body: data.subarray(p + 4, p + n) };
    else if (kind === KIND.BYTES) yield { kind, at: u64(dv.getUint32(p, true), dv.getUint32(p + 4, true)), bytes: data.subarray(p + 8, p + n) };
    else yield { kind, presents: dv.getUint32(p, true) };
  }
}

// sink: { write(Uint8Array), end(meta) }; onEnd: called once the window's last present is handled
export function startCapture({ memory, wide = false, from = 0, frames = 1, shot = null, sink, log = () => {}, onEnd = null, host = '' }) {
  if (shot) from = Infinity;   // (until the session's shot of that name)
  const g = new Guest(memory, wide);
  const res = new Map(), vas = [], rootsigs = new Map(), titles = new Set();   // (titles: textures with backing)
  const count = { records: 0, prologue: 0, patches: 0, patchBytes: 0, recordBytes: 0 };
  let presents = 0, state = from > 0 ? 'prologue' : 'window', image = new Map();   // image: page -> what the capture has of it
  const write = (b) => { sink.write(b); if (b.length >= 8 && b[0] === KIND.RECORD) count.recordBytes += b.length; };
  sink.write(new Uint8Array([...new TextEncoder().encode(MAGIC), VERSION, 0, 0, 0]));
  if (state === 'window') write(entry(KIND.WINDOW, [0]));
  log(`gpu capture: ${frames} frame${frames === 1 ? '' : 's'} after ${shot ? `the session's shot "${shot}"` : `present ${from}`}`);

  const findVA = (va) => {
    let lo = 0, hi = vas.length;
    while (lo < hi) { const m = (lo + hi) >> 1; if (vas[m][0] <= va) lo = m + 1; else hi = m; }
    const e = vas[lo - 1]; return e && va < e[1] ? { r: e[2], offset: va - e[0] } : null;
  };
  // ---- what a record reads of guest memory: [a, e) ranges ----
  function reads(op, at, n, out, late) {
    g.refresh();
    const lim = g.u8.length;
    const buf = (r, off = 0, size) => {
      if (!r?.backing) return;
      if (r.dim !== 0) { out.push([r.backing, r.backing + r.bytes]); return; }
      if (off < r.size) out.push([r.backing + off, r.backing + Math.min(r.size, off + (size ?? r.size - off))]);
    };
    const atVA = (va, size) => { const f = va && findVA(va); if (f) buf(f.r, f.offset, size); };
    const desc = (p) => {   // a descriptor's words at p: what it names
      if (p + 32 > lim) return;
      const d = g.u32.subarray(p / 4, p / 4 + 8);
      if (d[0] === GPU.D_CBV) atVA(u64(d[2], d[3]), d[4] || 65536);
      else if (d[0] >= GPU.D_RTV && d[0] <= GPU.D_UAV) { const r = res.get(d[1]); if (r?.dim === 0) { const e = elementBytes(d); buf(r, viewFrom(d, e), d[5] ? d[5] * e : undefined); } else buf(r); }
    };
    if (op === GPU.R_RESOURCE) { const r = res.get(g.u32[at / 4]); if (r?.dim) buf(r); return; }
    if (op !== GPU.R_EXECUTE) return;
    for (const r of titles) buf(r);
    const w = g.u32.subarray(at / 4, at / 4 + (n >> 2)), rs = [null, null];
    for (let i = 1; i < w.length;) {
      const op = w[i] & 0xFFFF, len = w[i] >>> 16, a = w.subarray(i + 1, i + 1 + len); i += 1 + len;
      switch (op) {
      case GPU.L_ROOTSIG: rs[a[0]] = rootsigs.get(a[1]) ?? null; break;
      case GPU.L_TABLE: {   // the table's rows, as the root signature has them (an unbounded range: 1,024 rows)
        const t = u64(a[2], a[3]), p = rs[a[0]]?.params[a[1]];
        for (const rg of p?.type === 0 ? p.ranges : [{ offset: 0, count: 1 }]) {
          const first = g.gp(t + 32 * rg.offset), rows = rg.count === 0xFFFFFFFF ? 1024 : rg.count;
          out.push([first, first + 32 * rows]);
          for (let k = 0; k < rows; k++) desc(first + 32 * k);
        }
        break;
      }
      case GPU.L_ROOT_VIEW: atVA(u64(a[3], a[4]), rs[a[0]]?.params[a[1]]?.type === 2 ? 65536 : undefined); break;
      case GPU.L_VB: for (let k = 0; k < a[1]; k++) { const o = 2 + 4 * k; if (a[o + 2]) atVA(u64(a[o], a[o + 1]), a[o + 2]); } break;
      case GPU.L_IB: if (a[2]) atVA(u64(a[0], a[1]), a[2]); break;
      case GPU.L_DRAW_INDEXED_X: { const n = a[3] * (a[2] === 57 ? 2 : 4), p = g.gp(u64(a[0], a[1])); atVA(u64(a[0], a[1]), n); out.push([p, p + n]); break; }
      case GPU.L_DRAW_INDIRECT: case GPU.L_DRAW_INDEXED_INDIRECT: buf(res.get(a[0]), u64(a[1], a[2]), 20); break;
      case GPU.L_DISPATCH_INDIRECT: buf(res.get(a[0]), u64(a[1], a[2]), 12); break;
      case GPU.L_COPY_BUFFER: buf(res.get(a[3]), u64(a[4], a[5]), u64(a[6], a[7])); break;
      case GPU.L_COPY_RESOURCE: buf(res.get(a[1])); break;
      case GPU.L_COPY_TEXTURE: { const s = res.get(a[13]); if (a[14] === 1) buf(s, u64(a[16], a[17]), a[22] * Math.max(1, a[20]) * Math.max(1, a[21])); else buf(s); break; }
      case GPU.L_RESOLVE: buf(res.get(a[2])); break;
      case GPU.L_BLIT: buf(res.get(a[6])); break;
      case GPU.L_GENERATE_MIPS: buf(res.get(a[0])); break;
      case GPU.L_CLEAR_RTV: case GPU.L_CLEAR_DSV: case GPU.L_CLEAR_UAV: buf(res.get(a[1])); break;
      case GPU.L_MEM_COPY: { const s = g.gp(u64(a[2], a[3])); out.push([s, s + u64(a[4], a[5])]); break; }
      case GPU.L_MEM_WAIT: { const p = g.gp(u64(a[0], a[1])); late.push([p, p + (a[7] || 8)]); break; }
      default: break;
      }
    }
  }
  // the pages of `ranges` that differ from the image, as BYTES entries (and the image takes them)
  function patches(ranges, into, dedup = true) {
    g.refresh();
    const u8 = g.u8, u32 = g.u32, lim = u8.length, pages = [];
    ranges.sort((x, y) => x[0] - y[0]);
    let last = -1;
    for (const [a, e] of ranges) {
      for (let p = Math.max(last + 1, Math.floor(a / PAGE)), end = Math.ceil(Math.min(e, lim) / PAGE); p < end; p++) {
        last = p;
        if (dedup) {
          const img = image.get(p), base = p * (PAGE / 4);
          let same = !!img;
          if (img) for (let i = 0; i < PAGE / 4; i++) if (img[i] !== u32[base + i]) { same = false; break; }
          if (same) continue;
          if (img) img.set(u32.subarray(base, base + PAGE / 4)); else image.set(p, u32.slice(base, base + PAGE / 4));
        }
        pages.push(p);
      }
    }
    for (let i = 0; i < pages.length;) {   // runs of pages, one entry each
      let j = i + 1; while (j < pages.length && pages[j] === pages[j - 1] + 1) j++;
      const a = pages[i] * PAGE, e = Math.min(lim, pages[j - 1] * PAGE + PAGE);
      into.push(entry(KIND.BYTES, [a % 4294967296, Math.floor(a / 4294967296)], u8.subarray(a, e)));
      count.patches++; count.patchBytes += e - a; i = j;
    }
  }

  // ---- the prologue: what makes and fills objects, let go once nothing needs it ----
  // An entry: its gpu.cap bytes, the keys it still writes (a texture's subresource "id/mip/layer", a buffer's 64 KiB
  // part "id/b<n>", a resource itself "id"), and the entries it keeps (pins: what wrote what it reads, the resources
  // it touches). It is let go when it writes nothing current and no entry kept pins it.
  const pro = [], writers = new Map(), keysOf = new Map(), made = new Map();
  let dropped = 0;
  const drop = (e) => {
    if (e.gone || e.keys.size || e.pinnedBy || e.always) return;
    e.gone = true; e.chunks = null; dropped++;
    for (const p of e.pins) { p.pinnedBy--; drop(p); }
  };
  const unwrite = (k) => { const ws = writers.get(k); if (!ws) return; writers.delete(k); for (const w of ws) { w.keys.delete(k); drop(w); } };
  const keep = (chunks, { writes = [], covers = [], reads = [], ids = [], always = false, key = null } = {}) => {
    const e = { chunks, keys: new Set(), pins: [], pinnedBy: 0, always, gone: false };
    const pin = (p) => { if (p && !p.gone && p !== e) { e.pins.push(p); p.pinnedBy++; } };
    for (const k of reads) for (const w of writers.get(k) || []) pin(w);
    for (const id of ids) pin(made.get(id));
    for (const k of covers) unwrite(k);
    for (const k of [...writes, ...(key ? [key] : [])]) {
      let ws = writers.get(k); if (!ws) writers.set(k, ws = new Set()); ws.add(e); e.keys.add(k);
      const id = +k.split('/')[0]; let ks = keysOf.get(id); if (!ks) keysOf.set(id, ks = new Set()); ks.add(k);
    }
    pro.push(e); count.prologue++;
    if (dropped > 4096 && dropped * 2 > pro.length) { const live = pro.filter((x) => !x.gone); pro.length = 0; pro.push(...live); dropped = 0; }
    return e;
  };
  const subs = (r, mip, first, n) => { const out = []; if (!r) return out; for (let l = first; l < first + n; l++) out.push(`${r.id}/${mip}/${r.dim === 3 ? 0 : l}`); return out; };
  const allSubs = (r) => { const out = []; if (!r) return out; for (let m = 0; m < (r.mips || 1); m++) out.push(...subs(r, m, 0, r.dim === 3 ? 1 : r.depth || 1)); return out; };
  const parts = (r, a, e, whole) => {   // a buffer's 64 KiB parts in [a, e): all it touches, or only those all inside it (whole)
    const out = []; if (!r) return out;
    const size = Math.max(1, r.size); e = Math.min(e, size);
    const first = whole ? Math.ceil(a / CHUNK) : Math.floor(a / CHUNK), last = whole ? (e >= size ? Math.ceil(size / CHUNK) : Math.floor(e / CHUNK)) : Math.ceil(e / CHUNK);
    for (let c = first; c < last; c++) out.push(`${r.id}/b${c}`);
    return out;
  };
  const keysOfRes = (r) => (r ? [...(keysOf.get(r.id) || [])] : []);
  const level = (r, mip) => [Math.max(1, r.width >> mip), Math.max(1, r.height >> mip), r.dim === 3 ? Math.max(1, r.depth >> mip) : 1];
  const subOf = (r, s) => [s % (r.mips || 1), Math.floor(s / (r.mips || 1))];
  const sourceBytes = (r, off, n) => { const out = []; if (r?.backing && r.dim === 0) patches([[r.backing + off, r.backing + Math.min(r.size, off + n)]], out, false); return out; };
  // a list's work that writes a resource from another or from guest memory, each as a list of its own
  function prologueList(at, n) {
    const w = g.u32.subarray(at / 4, at / 4 + (n >> 2));
    let replay = 0;   // (words run before, GPU_L_REPLAY: their work is kept already)
    for (let i = 1; i < w.length;) {
      const op = w[i] & 0xFFFF, len = w[i] >>> 16, a = w.subarray(i + 1, i + 1 + len), again = replay > 0; i += 1 + len; replay -= 1 + len;
      if (op === GPU.L_REPLAY) { replay = a[0]; continue; }
      if (again) continue;
      const list = () => { const words = new Uint32Array(2 + len); words[0] = w[0]; words[1] = w[i - 1 - len]; words.set(a, 2); return entry(KIND.RECORD, [GPU.R_EXECUTE], new Uint8Array(words.buffer)); };
      switch (op) {
      case GPU.L_COPY_BUFFER: {
        const d = res.get(a[0]), s = res.get(a[3]), dof = u64(a[1], a[2]), sof = u64(a[4], a[5]), bytes = u64(a[6], a[7]);
        keep([...sourceBytes(s, sof, bytes), list()], { writes: parts(d, dof, dof + bytes, false), covers: parts(d, dof, dof + bytes, true), reads: parts(s, sof, sof + bytes, false), ids: [a[0], a[3]] }); break;
      }
      case GPU.L_COPY_RESOURCE: {
        const d = res.get(a[0]), s = res.get(a[1]); if (!d || !s) break;
        const all = d.dim === 0 ? parts(d, 0, Math.min(d.size, s.size), false) : allSubs(d);
        keep([...(s.dim === 0 ? sourceBytes(s, 0, s.size) : []), list()], { writes: all, covers: d.dim === 0 ? parts(d, 0, Math.min(d.size, s.size), true) : all, reads: keysOfRes(s), ids: [a[0], a[1]] }); break;
      }
      case GPU.L_COPY_TEXTURE: {
        const d = res.get(a[0]), s = res.get(a[13]); if (!d || !s) break;
        let writes = [], covers = [], reads = [], src = [];
        if (a[1] === 1) { const off = u64(a[3], a[4]), bytes = a[9] * Math.max(1, a[7]) * Math.max(1, a[8]); writes = parts(d, off, off + bytes, false); covers = parts(d, off, off + bytes, true); }
        else { const [m, l] = subOf(d, a[2]); writes = subs(d, m, l, 1); const [W, H] = level(d, m), blocks = (r, k) => level(r, k).slice(0, 2).map((v) => Math.ceil(v / dxgiBlock(r.format)[0])).join(); if (!a[10] && !a[11] && !a[12] && !a[23] && (a[14] === 1 ? a[19] >= W && a[20] >= H : blocks(s, subOf(s, a[15])[0]) === blocks(d, m))) covers = writes; }
        if (a[14] === 1) { const off = u64(a[16], a[17]), bytes = a[22] * Math.max(1, a[20]) * Math.max(1, a[21]); src = sourceBytes(s, off, bytes); reads = parts(s, off, off + bytes, false); }
        else { const [m, l] = subOf(s, a[15]); reads = subs(s, m, l, 1); }
        keep([...src, list()], { writes, covers, reads, ids: [a[0], a[13]] }); break;
      }
      case GPU.L_RESOLVE: { const d = res.get(a[0]), s = res.get(a[2]); if (!d || !s) break; const [m, l] = subOf(d, a[1]), [sm, sl] = subOf(s, a[3]), k = subs(d, m, l, 1); keep([list()], { writes: k, covers: k, reads: subs(s, sm, sl, 1), ids: [a[0], a[2]] }); break; }
      case GPU.L_BLIT: { const d = res.get(a[0]), s = res.get(a[6]); if (!d || !s) break; const [m, l] = subOf(d, a[1]), [sm, sl] = subOf(s, a[7]); keep([list()], { writes: subs(d, m, l, 1), reads: subs(s, sm, sl, 1), ids: [a[0], a[6]] }); break; }
      case GPU.L_GENERATE_MIPS: {
        const r = res.get(a[0]); if (!r) break;
        const out = []; for (let m = a[2] + 1; m < a[2] + a[3]; m++) out.push(...subs(r, m, a[4], r.dim === 3 ? 1 : a[5]));
        keep([list()], { writes: out, covers: out, reads: subs(r, a[2], a[4], r.dim === 3 ? 1 : a[5]), ids: [a[0]] }); break;
      }
      case GPU.L_CLEAR_RTV: case GPU.L_CLEAR_DSV: case GPU.L_CLEAR_UAV: {
        const r = res.get(a[1]); if (!r) break;
        if (r.dim === 0) {   // the bytes the back ends write (a target's clear: none); a part it writes some of still needs what filled the rest
          const c = op === GPU.L_CLEAR_UAV ? bufferClear(a, a.slice(8, 12), a[12] === 1, r.size) : null; if (!c?.n) break;
          keep([list()], { writes: parts(r, c.off, c.off + c.n, false), covers: parts(r, c.off, c.off + c.n, true), ids: [a[1]] }); break;
        }
        const k = r.dim === 3 ? subs(r, a[4], 0, 1) : subs(r, a[4], a[6], Math.max(1, a[7] === 0xFFFFFFFF ? r.depth - a[6] : a[7] || 1));
        const some = (op === GPU.L_CLEAR_RTV && len >= 16) || (op === GPU.L_CLEAR_DSV && len >= 15);   // (rectangles: the rest stays as it was)
        keep([list()], { writes: k, covers: r.dim === 3 || some ? [] : k, ids: [a[1]] }); break;
      }
      case GPU.L_BUFFER_HOME: { const r = res.get(a[0]), off = u64(a[1], a[2]); for (const k of parts(r, off, off + u64(a[3], a[4]), true)) unwrite(k); break; }   // (its bytes are the app's again)
      default: break;
      }
    }
  }
  function prologue(op, at, n) {
    const rec = () => entry(KIND.RECORD, [op], g.bytes(at, n));
    const w = g.u32.subarray(at / 4, at / 4 + Math.min(n >> 2, 16));
    switch (op) {
    case GPU.R_RESOURCE: { const e = keep([rec()], { key: `${w[0]}` }); made.set(w[0], e); break; }
    case GPU.R_DESTROY: {
      const id = w[0], e = made.get(id); made.delete(id);
      for (const k of keysOf.get(id) || []) unwrite(k);
      keysOf.delete(id);
      if (e && !e.gone) keep([rec()], { ids: [id] }).destroys = e;
      break;
    }
    case GPU.R_ROOTSIG: case GPU.R_PSO: case GPU.R_SHADER: case GPU.R_SAMPLER: case GPU.R_PIPELINE: keep([rec()], { always: true }); break;
    case GPU.R_WRITE_TEXTURE: {
      const r = res.get(w[0]); if (!r) break;
      const [W, H, D] = level(r, w[1]), [bl] = dxgiBlock(r.format), k = r.dim === 3 ? subs(r, w[1], 0, 1) : subs(r, w[1], w[4], Math.max(1, w[7]));
      const whole = !w[2] && !w[3] && w[5] >= W && w[6] >= Math.min(H, Math.ceil(H / bl) * bl) && (r.dim !== 3 || (!w[4] && w[7] >= D));
      keep([rec()], { writes: k, covers: whole ? k : [], ids: [w[0]] }); break;
    }
    case GPU.R_WRITE_BUFFER: {
      const r = res.get(w[0]); if (!r) break;
      const all = parts(r, 0, r.size, false), k = parts(r, w[1], w[1] + w[2], false);
      keep([rec()], { writes: k, covers: w[3] === GPU.WRITE_DISCARD ? all : parts(r, w[1], w[1] + w[2], true), ids: [w[0]] }); break;
    }
    case GPU.R_EXECUTE: prologueList(at, n); break;
    default: break;
    }
  }
  function beginWindow() {
    state = 'window'; image = new Map();
    let n = 0;
    for (const e of pro) if (!e.gone && !(e.destroys && e.destroys.gone)) { for (const c of e.chunks) write(c); n++; }
    log(`gpu capture: the window begins after present ${presents}: ${n} records kept of ${count.prologue} before it`);
    pro.length = 0; writers.clear(); keysOf.clear(); made.clear();
    write(entry(KIND.WINDOW, [presents]));
  }
  // the resources, root signatures and their addresses, followed in both parts
  function follow(op, at, n) {
    const w = g.u32.subarray(at / 4, at / 4 + Math.min(n >> 2, 15));
    if (op === GPU.R_RESOURCE) {
      const r = { id: w[0], dim: w[1], format: w[2], size: u64(w[3], w[4]), width: w[3], height: w[5], depth: w[6], mips: w[7], flags: w[9], backing: g.addr(w[11], n >= 60 ? w[14] : 0), va: u64(w[12], w[13]) };
      if (r.dim) r.bytes = textureBytes(r);
      res.set(r.id, r);
      if (r.dim === 0) { const k = vas.findIndex((e) => e[0] > r.va); vas.splice(k < 0 ? vas.length : k, 0, [r.va, r.va + r.size, r]); }
      else if (r.backing) titles.add(r);
    } else if (op === GPU.R_DESTROY) {
      const r = res.get(w[0]); res.delete(w[0]); titles.delete(r);
      const k = vas.findIndex((e) => e[2] === r); if (k >= 0) vas.splice(k, 1);
    } else if (op === GPU.R_ROOTSIG) rootsigs.set(w[0], parseRootSignature(g.copy(at + 8, w[1])));
  }
  function end(complete) {
    if (state === 'done') return null;
    const was = state; state = 'done'; image = null;
    const meta = { version: VERSION, host, wide, from: Number.isFinite(from) ? from : null, ...(shot ? { shot } : {}), frames, complete, captured: complete ? frames : Math.max(0, presents - from), window: was === 'window',
      memoryBytes: memory.buffer.byteLength, records: count.records, prologueKept: count.prologue, patches: count.patches, patchBytes: count.patchBytes,
      note: 'This capture holds the app\'s data (its buffers, textures and shaders): keep it under out/, never commit or share it.' };
    log(`gpu capture: ${complete ? 'done' : 'ended early'}: ${count.records} records, ${(count.patchBytes / 1048576).toFixed(1)} MiB of guest memory in ${count.patches} parts`);
    return sink.end(meta);
  }
  return {
    get state() { return state; },
    end: () => end(false),
    // the ring's handler, wrapped: each record seen before it is handled
    wrap(handle) {
      return (op, at, n) => {
        if (state === 'done') return handle(op, at, n);
        if (state === 'prologue' && presents >= from) beginWindow();
        if (shot && from === Infinity && op === GPU.R_MARK && new TextDecoder().decode(g.copy(at, n)).replace(/\0+$/, '') === `shot ${shot}`) from = presents;   // (the next record begins the window)
        g.refresh();
        if (op !== GPU.R_DESTROY) follow(op, at, n);
        let out = null, late = null;
        if (state === 'window') {
          out = []; late = [];
          const ranges = []; reads(op, at, n, ranges, late);
          if (ranges.length) patches(ranges, out);
          out.push(entry(KIND.RECORD, [op], g.bytes(at, n))); count.records++;
        } else prologue(op, at, n);
        if (op === GPU.R_DESTROY) follow(op, at, n);
        const after = () => {
          if (out) {
            if (late.length) { const extra = []; patches(late, extra); out.splice(out.length - 1, 0, ...extra); }   // (what a wait waited for: there when it was done)
            for (const b of out) write(b);
          }
          if (op === GPU.R_PRESENT) { presents++; if (state === 'window' && presents >= from + frames) { end(true); onEnd?.(); } }
        };
        const r = handle(op, at, n);
        if (r && typeof r.then === 'function') return r.then((v) => { after(); return v; });
        after(); return r;
      };
    },
  };
}
