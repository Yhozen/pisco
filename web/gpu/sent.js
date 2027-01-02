// SPDX-License-Identifier: GPL-2.0-or-later
// What a back end sends to the GPU of buffers that live in guest memory, what it counts of all it sends, and the
// check that no write of the app's was missed. Both back ends keep the same account: the page's (backend.js) sends
// what it says; Node's (null.js) only counts what the page's would send, so a test without a GPU can hold a number.
//
// A buffer's bytes are sent before the work that reads them, the ranges it reads. What was sent of a buffer stays
// current on the GPU where guest memory changes only by a call the front end reports (GPU_L_BUFFER_HOME, or a memory
// operation at its address): a buffer of a Vulkan app's that the app cannot map, and Direct3D 11's buffers but
// staging ones (GPU_RESOURCE_REPORTED, rt/windows/d3d11.c). Others' bytes are sent again in each segment that reads
// them (Direct3D 12's, which an app maps and writes with no call; one of an upload heap that is read so time after
// time is compared, below). What is current is kept by blocks of 256 bytes
// (r.sentMap, one byte a block; r.unsent, the blocks that are not; r.full, how many are current in each group of 64
// blocks, 16 KiB): a range read is widened to whole blocks, a report makes the blocks it touches not current, so
// either costs the blocks it covers and no more (a list of ranges, cut by each of a frame's 6,000 reports of a
// constant buffer, cost the page 40 ms a frame), and a group all current, or with none, is passed at once (a dynamic
// buffer of 1 MiB is reported whole at each Unmap and read from a draw's offset to its end: block by block, that was
// 11 % of the page's thread in BioShock Remastered's first level). A large range of a buffer that
// changes in a few pages is compared page by page with a copy of what the GPU has (r.shadow, shadow.js), and only the
// pages that differ are sent.
//
// The account (stats.sent; a line at the end of a run): bytes sent each frame, by kind
//   static    a reported buffer the app cannot read (Direct3D 11's immutable and default ones)
//   dynamic   a reported buffer the app maps for writing (Direct3D 11's dynamic ones)
//   mapped    a buffer not reported: sent each time work reads it (Direct3D 12's, a staging one, a mapped Vulkan one)
//   guest     guest memory no resource holds (an index buffer at an app address)
//   constants root constants (Direct3D 12's, Vulkan's push constants)
//   textures  texels: a texture in guest memory, an explicit record's write (Direct3D 9's, Direct3D 11's)
//   records   an explicit record's write of a buffer (Direct3D 9's)
// and the writes (writeBuffer and writeTexture calls) that carried them; and the GPU buffers the page makes for buffers
// (now and at most, with the 64 KiB a buffer that holds constant buffers gets past its end: GPU_RESOURCE_CBV_TAIL).
//
// SW_GPU_VERIFY=1: every buffer whose sent bytes are kept (sends) gets its copy from its creation, all it is sent goes
// through that copy, and each time work reads a range of it the bytes counted as on the GPU (sent, not since
// reported, not written by the GPU) are compared with guest memory. A block (256 bytes) that differs is noted; once it is still
// different and still unreported 6 presents later (the front end may be 3 frames ahead, writing what a later report
// covers), it is said: the buffer, the byte, its two values, and the last report of the buffer. Its count is in the
// account's line.
import { shadows } from './shadow.js';
import { GPU } from './cmd.gen.js';

// (LARGES: how often a large range of one is sent before it gets a copy; COPIED: the largest that gets one)
const LARGES = 4, COPIED = 128 << 20;
export const WRITE_ONLY = 0x40000000, REPORTED = 0x10000000, CBV_TAIL = 0x80000000, READ_LATE = 0x08000000, UPLOAD = 0x04000000;
// ranges [a, e) of a buffer's bytes, sorted and apart: with one more, without one, and the parts of one that are in
// the list (inside) or in none of it
export const rangesWith = (l, a, e) => { const out = []; for (const [x, y] of l) { if (y < a || x > e) out.push([x, y]); else { a = Math.min(a, x); e = Math.max(e, y); } } out.push([a, e]); return out.sort((p, q) => p[0] - q[0]); };
export const rangesWithout = (l, a, e) => { const out = []; for (const [x, y] of l) { if (y <= a || x >= e) out.push([x, y]); else { if (x < a) out.push([x, a]); if (y > e) out.push([e, y]); } } return out; };
export const rangesPart = (l, a, e, inside) => {
  const out = [];
  for (const [x, y] of l) { if (y <= a) continue; if (x >= e) break; if (inside) out.push([Math.max(a, x), Math.min(e, y)]); else if (x > a) out.push([a, x]); a = Math.max(a, y); }
  if (!inside && a < e) out.push([a, e]);
  return out;
};
// spans [start, end) as numbers in pairs, l[0] to l[n - 1]: sorted by their starts and merged in place, those `gap` bytes
// apart or less too. How many numbers are left. (No object is made a span: at Rise of the Tomb Raider's 1,200 draws a
// frame the spans as arrays were the most garbage the page made)
let sortKeys = new Float64Array(256), sortEnds = new Float64Array(256);
const PLACES = 2 ** 20;   // (a key: the start, times this, plus the span's place: whole in a double up to 8 GiB)
const sortSpans = (l, n) => {
  if (n <= 32) {
    for (let k = 2; k < n; k += 2) { const a = l[k], e = l[k + 1]; let j = k - 2; for (; j >= 0 && l[j] > a; j -= 2) { l[j + 2] = l[j]; l[j + 3] = l[j + 1]; } l[j + 2] = a; l[j + 3] = e; }
    return;
  }
  const c = n / 2;
  if (c > PLACES) { const all = Array.from({ length: c }, (_, k) => [l[2 * k], l[2 * k + 1]]).sort((x, y) => x[0] - y[0]); all.forEach(([a, e], k) => { l[2 * k] = a; l[2 * k + 1] = e; }); return; }
  if (sortKeys.length < c) { sortKeys = new Float64Array(2 * c); sortEnds = new Float64Array(2 * c); }
  for (let k = 0; k < c; k++) { sortKeys[k] = l[2 * k] * PLACES + k; sortEnds[k] = l[2 * k + 1]; }
  sortKeys.subarray(0, c).sort();
  for (let k = 0; k < c; k++) { const p = sortKeys[k] % PLACES; l[2 * k] = (sortKeys[k] - p) / PLACES; l[2 * k + 1] = sortEnds[p]; }
};
export const mergeSpans = (l, n, gap = 0) => {
  for (let k = 2; k < n; k += 2) if (l[k] < l[k - 2]) { sortSpans(l, n); break; }
  let m = 0;
  for (let k = 2; k < n; k += 2) {
    if (l[k] <= l[m + 1] + gap) { if (l[k + 1] > l[m + 1]) l[m + 1] = l[k + 1]; } else { m += 2; l[m] = l[k]; l[m + 1] = l[k + 1]; }
  }
  return n ? m + 2 : 0;
};
// A fill of a buffer's bytes in the middle of a list (GPU_L_MEM_FILL) that needs no wait for the work before it: whole
// words of a buffer the app cannot read and whose writes are all reported (Direct3D 11's default ones). The back end
// sends what the segment still reads of the buffer, then fills guest memory and the GPU's copy and holds the range
export const fillsInOrder = (r, off, n) => r.dim === 0 && !!r.backing && !!(r.flags & WRITE_ONLY) && !!(r.flags & REPORTED) && n > 0 && off % 4 === 0 && n % 4 === 0 && r.backing % 4 === 0 && off + n <= r.size;
export const word4 = (r, off, n) => [Math.floor(off / 4) * 4, Math.min(Math.ceil(r.size / 4) * 4, Math.ceil((off + n) / 4) * 4)];
const KINDS = ['static', 'dynamic', 'mapped', 'guest', 'constants', 'textures', 'records'];
const LAG = 6, BLOCK = 256, GAP = 16, GROUP = 64;   // (GAP: unsent runs this many blocks apart, or less, go in one write)

// blocks [s, t) of r made current (v 1) or not (v 0): r.sentMap, r.unsent and r.full kept; a group wholly in the range
// is set at once (a typed array's fill), one already so is passed
const setBlocks = (r, s, t, v) => {
  const m = r.sentMap, full = r.full;
  for (let k = s; k < t;) {
    const gi = k / GROUP | 0, ge = Math.min(m.length, (gi + 1) * GROUP), end = Math.min(t, ge), n = full[gi];
    if (n === (v ? ge - gi * GROUP : 0)) { k = end; continue; }   // (the group is so already)
    if (k === gi * GROUP && end === ge) { m.fill(v, k, end); r.unsent += v ? n - (ge - k) : n; full[gi] = v ? ge - k : 0; k = end; continue; }
    for (; k < end; k++) if (m[k] !== v) { m[k] = v; if (v) { r.unsent--; full[gi]++; } else { r.unsent++; full[gi]--; } }
  }
};

// g: the guest's memory (ring.js); write(r, offset, buffer, at, n): n bytes at `at` of an ArrayBuffer (the guest's, or the
// copies') to the GPU (none: only counted). (No view of the bytes: at 1,350 writes a frame the views were garbage)
// place: where the ring is, { head(): the place up to which the app has published records, at(): that of the record being
// run } (none: no compare counts for a report, `saw`). Bytes since the start, not the ring's 32-bit places: a buffer may be compared once and
// written for hours after, and 2 GiB of records later a place of then would seem ahead
export function sentBook({ memory, wide, g, log, write = null, verify = false, place = null }) {
  const copies = shadows(memory, wide, log);
  let submits = 0;   // GPU_R_SUBMIT records seen (`changed`)
  // the account: this frame's, the sums, the first frame's and the most a frame
  const zero = () => Object.fromEntries([['bytes', 0], ['writes', 0], ...KINDS.map((k) => [k, 0])]);
  const stats = { frames: 0, again: 0, frame: zero(), sum: zero(), first: null, most: 0, seen: 0, verify: verify ? { compared: 0, missed: 0 } : null, buffers: { n: 0, bytes: 0, most: 0 } };
  const count = (kind, n) => { const f = stats.frame; f.bytes += n; f.writes++; f[kind] += n; };
  const kindOf = (r) => (r.flags & REPORTED ? (r.flags & WRITE_ONLY ? 'static' : 'dynamic') : 'mapped');
  // what was sent of it stays current until a report: a reported buffer, a Vulkan buffer the app cannot map
  const sends = (r) => !!(r.flags & REPORTED) || (!!(r.flags & WRITE_ONLY) && r.id >= GPU.ID_VULKAN);
  // compared page by page in a large range: a mapped Vulkan buffer; a reported one the app has written (r.reported)
  // and the GPU has not (its copy would not have the GPU's bytes: held ones are not read back); a Direct3D 12 upload
  // heap's that work reads again and again (Metro Exodus writes a frame's constants and vertices into a few of
  // them, and its 18 lists a frame each read most of it: 88 MiB a frame sent, where 6 had changed. One that is read
  // once, a texture's texels on their way, is sent as it is: a copy would cost its size, and all of it sent once more)
  const compares = (r) => r.backing % 4 === 0 && r.size % 4 === 0
    && (r.flags & WRITE_ONLY ? !!(r.flags & REPORTED) && r.reported && !r.gpuWrote : r.id >= GPU.ID_VULKAN || !!(r.flags & REPORTED) || (!!(r.flags & UPLOAD) && r.larges >= LARGES && r.size <= COPIED));
  // (copies of parts of a buffer made on the GPU, backend.js uniformCopy: those that what is sent now makes old)
  const ages = (r, a, e) => { if (r.asUniform) for (const c of r.asUniform.values()) if (a < c.end && e > c.from) c.old = true; };
  const sendRaw = (r, u, v) => { ages(r, u, v); count(kindOf(r), v - u); if (write) { g.refresh(); write(r, u, g.buf, g.gp(r.backing + u), v - u); } };
  const sendKept = (r, a, e) => { ages(r, a, e); g.refresh(); copies.keep(r.shadow, g.gp(r.backing), a, e); count(kindOf(r), e - a); if (write) write(r, a, copies.buffer(r.shadow), copies.from(r.shadow) + a, e - a); };
  const send = (r, u, v) => { if (r.shadow) sendKept(r, Math.floor(u / 4) * 4, Math.min(Math.ceil(r.size / 4) * 4, Math.ceil(v / 4) * 4)); else sendRaw(r, u, v); };
  // A range compared since the submission began (GPU_R_SUBMIT; an app that sends none: every time) is not compared
  // again while nothing here wrote the buffer: what the app writes after a submit is not for its lists. vkQuake's
  // one submit a frame has three lists, and compared its 1 MiB buffer in the first and the third.
  // An app writes a buffer's bytes before it publishes the record that reports them. So a compare that began with the
  // ring's head past a report has seen that write, and has sent it: when the report is run, those bytes are current.
  // r.seenU to r.seenV: what the last compare looked at, r.seenAt: the head as it began. (Metro Exodus appends to two
  // vertex buffers of 8 MiB, 48 maps a frame, each reported whole and read from a draw's offset to the end: both were
  // compared again in each part of a frame, 8 ms of the page's thread.) Not for a buffer with bytes the GPU wrote: a
  // report says there that the app's are to be sent over them
  // A Direct3D 12 upload heap's bytes have no report: the app writes them before it publishes the list that reads them. So
  // a compare that began with the head past a list has seen all that list needs (Metro Exodus: 18 lists a frame, most
  // published before the first of them is run). Not once a list has waited for a fence that the CPU signals (`waited`): the
  // app may write what such a list reads until it signals.
  let waits = 0;
  const seen = (r) => !!place && r.seenV > r.seenU && r.seenWaits === waits && r.seenAt > place.at() && !r.gpuWrote && !r.held?.length;
  const saw = (r, u, v, head) => {
    if (!place) return;
    // (beside or over a range seen before and still good: both, as of the older look)
    if (seen(r) && u <= r.seenV && r.seenU <= v && (r.seenU < u || r.seenV > v)) { r.seenU = Math.min(r.seenU, u); r.seenV = Math.max(r.seenV, v); return; }
    r.seenU = u; r.seenV = v; r.seenAt = head; r.seenWaits = waits;
  };
  const changed = (r, u, v) => {
    const head = place ? place.head() : 0;   // (before the first byte is looked at)
    g.refresh();
    if (!r.shadow) { r.shadow = copies.alloc(r.size); sendKept(r, 0, r.size); r.cmpAt = submits; r.cmpU = 0; r.cmpV = r.size; saw(r, 0, Math.ceil(r.size / 4) * 4, head); return; }
    [u, v] = word4(r, u, v - u);
    if (submits && r.cmpAt === submits && r.cmpU <= u && v <= r.cmpV) return;
    const sh = r.shadow, ga = g.gp(r.backing);
    for (let p = u; p < v;) {   // each run of pages that differ, found in the module (shadow.js scan)
      const a = copies.scan(sh, ga, p, v, true); if (a >= v) break;
      p = copies.scan(sh, ga, a, v, false); sendKept(r, a, p);
    }
    if (r.cmpAt === submits && u <= r.cmpV && r.cmpU <= v) { r.cmpU = Math.min(r.cmpU, u); r.cmpV = Math.max(r.cmpV, v); }
    else { r.cmpAt = submits; r.cmpU = u; r.cmpV = v; }
    saw(r, u, v, head);
  };

  const sendPart = (r, u, v) => {   // (large: compared first)
    // (an upload heap's: what a compare saw is on the GPU, for every list published before that compare began)
    if (r.shadow && r.flags & UPLOAD && seen(r)) {
      if (u >= r.seenU && v <= r.seenV) { stats.again += v - u; return; }
      if (u >= r.seenU && u < r.seenV) { stats.again += r.seenV - u; u = r.seenV; } else if (v > r.seenU && v <= r.seenV) { stats.again += v - r.seenU; v = r.seenU; }
    }
    if (v - u < 65536) send(r, u, v); else if (compares(r)) changed(r, u, v); else { if (r.flags & UPLOAD) r.larges = (r.larges ?? 0) + 1; send(r, u, v); }
  };

  // ---- SW_GPU_VERIFY ----
  // buffers with blocks that differed: r.pend, a block's first byte -> the frame it was noted. (By the block, as writes
  // are reported: by the 4 KiB page, a slot of a slab (d3d11.c) written each frame took back what was noted of its
  // neighbours', and a write of theirs with no report was never said)
  const noted = new Set();
  let told = 0;
  const check = (r, a, e) => {
    g.refresh(); const ga = g.gp(r.backing); stats.verify.compared += e - a;
    for (let p = a; p < e;) {
      p = copies.scan(r.shadow, ga, p, e, true); if (p >= e) break;
      const page = p - p % 4096, end = Math.min(e, page + 4096), now = new Uint8Array(g.buf, ga, r.size), was = copies.bytes(r.shadow, 0, r.size);
      for (let b = p - p % BLOCK; b < end; b += BLOCK) {
        if (r.said?.has(b) || r.pend?.has(b)) continue;
        let k = Math.max(b, p); const q = Math.min(end, b + BLOCK); while (k < q && now[k] === was[k]) k++;
        if (k < q) { (r.pend ??= new Map()).set(b, stats.frames); noted.add(r); }
      }
      p = page + 4096;
    }
  };
  const look = () => {
    for (const r of noted) {
      for (const [b, at] of r.pend) {
        if (stats.frames - at < LAG) continue;
        r.pend.delete(b);
        if (!r.sentMap?.[b / BLOCK]) continue;   // (to be sent again)
        const [x0, y0] = word4(r, b, BLOCK); g.refresh();
        const now = new Uint8Array(g.buf, g.gp(r.backing), r.size), was = copies.bytes(r.shadow, 0, r.size);
        for (const [p, q] of r.held?.length ? rangesPart(r.held, x0, y0, false) : [[x0, y0]]) {
          let k = p; while (k < q && now[k] === was[k]) k++;
          if (k >= q) continue;
          stats.verify.missed++; (r.said ??= new Set()).add(b);   // (said once, until a report of it)
          if (told++ < 20) {
            const last = r.reportAt >= 0 ? `frame ${r.reportAt}, bytes ${r.reportFrom} to ${r.reportFrom + r.reportBytes}` : 'none';
            const who = r.flags & REPORTED ? (r.flags & WRITE_ONLY ? 'UpdateSubresource or a copy' : 'Unmap') : 'a memory operation';
            log(`gpu: SW_GPU_VERIFY: buffer ${r.id} (${kindOf(r)}), byte ${k}: ${now[k]} in guest memory, ${was[k]} on the GPU since frame ${at} or before, and no write of it reported (${who}); its last report: ${last}`);
          }
          break;
        }
      }
      if (!r.pend.size) noted.delete(r);
    }
  };

  // whether all of a buffer is current (a static one after its first frame): nothing any work reads of it is to be sent
  // (asked without `sends`: r.unsent is there only on a buffer for which that is true, and the flags it asks never change)
  const settled = (r) => r.unsent === 0 && !r.held?.length && !verify;
  // A block with bytes the GPU wrote (held): the rest of it, [a, e), is sent as it is, and the block marked once every
  // part of it was looked at (`upload`: a range read is of whole blocks, so all its parts are in it). It is current then as
  // any other: a hold ends only by a report, which marks its blocks. (These parts were sent again in each segment that
  // read them: Metro Exodus keeps instances the GPU writes among its own in a buffer of 465 MiB, and 2,500 parts of
  // about 128 bytes went each frame, each a copy of its own for the browser's GPU process)
  const edges = []; let nEdges = 0;
  const edge = (r, k, a, e) => { if (r.sentMap[k]) { if (verify && r.shadow) check(r, a, e); return; } sendPart(r, a, e); edges[nEdges++] = k; };
  // [x, y) of a buffer whose sent bytes are kept, held by nothing: its blocks that are not current sent, and marked so
  const blocks = (r, x, y) => {
    const m = r.sentMap, size4 = Math.ceil(r.size / 4) * 4, full = r.full, fast = !(verify && r.shadow);   // (fast: no current run to check)
    // the blocks wholly in [x, y) (the last block: to the buffer's end); a part of one beside held bytes: `edge`
    const b0 = Math.ceil(x / BLOCK), b1 = y >= size4 ? m.length : Math.floor(y / BLOCK);
    if (x < b0 * BLOCK) edge(r, b0 - 1, x, Math.min(y, b0 * BLOCK));
    if (b1 < m.length && b1 >= b0 && b1 * BLOCK < y) edge(r, b1, b1 * BLOCK, y);
    if (b0 >= b1) return;
    let run = -1, last = -1, cur = -1;   // (the run of blocks to send: its first and its last not current; cur: a run of current ones, checked)
    for (let k = b0; k < b1; k++) {
      // (a whole group all current is passed; one with none current is a run's 64 blocks at once)
      const whole = fast && k % GROUP === 0 && k + GROUP <= b1 ? full[k / GROUP] : -1;
      if (whole === GROUP) { k += GROUP - 1; continue; }
      if (m[k]) { if (!fast && cur < 0) cur = k; continue; }
      if (cur >= 0) { check(r, cur * BLOCK, Math.min(size4, k * BLOCK)); cur = -1; }
      if (run >= 0 && k - last > GAP) { sendPart(r, run * BLOCK, Math.min(size4, (last + 1) * BLOCK)); setBlocks(r, run, last + 1, 1); run = k; } else if (run < 0) run = k;
      last = k;
      if (whole === 0) { k += GROUP - 1; last = k; }
    }
    if (cur >= 0) check(r, cur * BLOCK, Math.min(size4, b1 * BLOCK));
    if (run >= 0) { sendPart(r, run * BLOCK, Math.min(size4, (last + 1) * BLOCK)); setBlocks(r, run, last + 1, 1); }
  };

  return {
    copies, stats, sends, compares, count, send, changed,
    submit() { submits++; },
    // the queue waited for a fence that no GPU_R_SIGNAL writes: the CPU does
    waited() { waits++; },
    // a buffer is made: with SW_GPU_VERIFY, the copy of what the GPU has of it (zeros, as a new GPU buffer is)
    created(r) {
      if (r.dim === 0) { const b = stats.buffers; r.gpuBytes = Math.ceil(r.size / 4) * 4 + (r.flags & CBV_TAIL ? 65536 : 0); b.n++; b.bytes += r.gpuBytes; b.most = Math.max(b.most, b.bytes); }
      if (verify && r.dim === 0 && r.backing && sends(r) && r.backing % 4 === 0 && r.size % 4 === 0) r.shadow = copies.alloc(r.size); },
    destroyed(r) {
      if (r.gpuBytes) { stats.buffers.n--; stats.buffers.bytes -= r.gpuBytes; r.gpuBytes = 0; }
      if (r.shadow) { copies.free(r.shadow); r.shadow = null; } noted.delete(r); },
    // [a, e) of r is read by work (a, e multiples of 4): what of it is not on the GPU is sent. A buffer whose sent
    // bytes are kept: by whole blocks, the runs of blocks not current, runs up to GAP blocks apart in one write (the
    // blocks between them are sent again as they are: a write costs more than a few KiB of bytes, and a ring of
    // constant buffers written one a draw is 16 bytes every 256)
    upload(r, a, e) {
      if (!sends(r)) { if (r.held?.length) for (const [x, y] of rangesPart(r.held, a, e, false)) sendPart(r, x, y); else sendPart(r, a, e); return; }
      if (!r.sentMap) r.sentMap = (r.unsent = Math.ceil(r.size / BLOCK), r.full = new Uint16Array(Math.ceil(r.unsent / GROUP)), new Uint8Array(r.unsent));
      if (settled(r)) return;
      const A = a - a % BLOCK, E = Math.min(Math.ceil(r.size / 4) * 4, Math.ceil(e / BLOCK) * BLOCK);
      if (!r.held?.length) { blocks(r, A, E); return; }
      nEdges = 0; for (const [x, y] of rangesPart(r.held, A, E, false)) blocks(r, x, y);
      for (let i = 0; i < nEdges; i++) setBlocks(r, edges[i], edges[i] + 1, 1);
    },
    settled,
    // whether an upload of [off, off + n) would send nothing: every block of it was sent and not written since
    current(r, off, n) {
      if (!sends(r) || !r.sentMap) return false;
      if (!r.unsent) return true;
      const [a, e] = word4(r, off, n); for (let k = Math.floor(a / BLOCK); k * BLOCK < e; k++) if (!r.sentMap[k]) return false;
      return true;
    },
    // guest bytes of a buffer written here, not on the GPU: its GPU copy is older
    stale(r, off, n) {
      r.cmpAt = 0; if (r.flags & UPLOAD) r.seenU = r.seenV = 0;
      const a = Math.floor(off / 4) * 4, e = Math.min(Math.ceil(r.size / 4) * 4, Math.ceil((off + n) / 4) * 4), m = r.sentMap;   // (word4's, no array made)
      if (m) setBlocks(r, Math.floor(a / BLOCK), Math.min(m.length, Math.ceil(e / BLOCK)), 0);
      if (r.pend) for (const b of r.pend.keys()) if (b < e && b + BLOCK > a) r.pend.delete(b);
      if (r.said) for (const b of r.said) if (b < e && b + BLOCK > a) r.said.delete(b);
    },
    // the front end reports a write of the app's (GPU_L_BUFFER_HOME)
    reported(r, off, n) { if (r.flags & REPORTED) r.reported = true; if (verify) { r.reportAt = stats.frames; r.reportFrom = off; r.reportBytes = n; }
      if (!seen(r)) { this.stale(r, off, n); return; }
      const e = off + n, u = r.seenU, v = r.seenV; stats.seen++;   // (what a compare has seen of it stays current)
      if (off < u) this.stale(r, off, Math.min(e, u) - off);
      if (e > v) { const a = Math.max(off, v); this.stale(r, a, e - a); }
    },
    // the GPU writes a buffer the app cannot read: what it writes is held on the GPU, so its copy would be old
    gpuWrote(r) { r.gpuWrote = true; },
    present() {
      const f = stats.frame; stats.frames++;
      if (!stats.first) stats.first = f;
      for (const k in f) stats.sum[k] += f[k];
      stats.most = Math.max(stats.most, f.bytes); stats.last = f; stats.frame = zero();
      if (noted.size) look();
    },
    // the account in a line: the first frame, then the frames after it (each a mean), by kind
    line() {
      const n = stats.frames, f = stats.first, s = stats.sum, rest = n > 1 ? n - 1 : 0, kb = (x) => (x / 1024).toFixed(1);
      const mean = (k) => (rest ? (s[k] - f[k]) / rest : 0);
      const kinds = KINDS.filter((k) => s[k]).map((k) => `${k} ${kb(mean(k))}`).join(', ');
      const b = stats.buffers, mb = (x) => (x / 1048576).toFixed(1);
      return `gpu sent: ${n} frames; the first ${f ? kb(f.bytes) : 0} KiB, then ${kb(mean('bytes'))} KiB a frame (${kinds || 'nothing'}; most ${kb(stats.most)}) in ${mean('writes').toFixed(1)} writes`
        + `; GPU buffers: ${b.n}, ${mb(b.bytes)} MiB (at most ${mb(b.most)})`
        + (stats.verify ? `; SW_GPU_VERIFY compared ${(stats.verify.compared / 1048576).toFixed(1)} MiB, ${stats.verify.missed} writes not reported` : '');
    },
  };
}
