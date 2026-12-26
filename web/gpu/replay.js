// SPDX-License-Identifier: GPL-2.0-or-later
// A GPU capture (capture.js) drawn again: its records written into a ring in a memory of its own, and its guest bytes
// put there before the record that reads them, for a back end that reads that ring as it reads an app's (null.js in
// Node, backend.js in the page; tools/gpu-replay.mjs). The memory is the capture's size with the ring after it, so
// every address is the one the app had. Waits (GPU_R_WAIT) are left out: the records come in an order the app's back
// end already ran them in. Bytes are put in only once the ring is empty, so the back end reads each record with the
// bytes the app's back end read it with; records with no bytes before them are written straight on.
import { GPU } from './cmd.gen.js';
import { Guest } from './ring.js';
import { KIND, entries } from './capture.js';

// the memory a replay needs: the capture's, then the ring (a 64-bit memory past 4 GiB)
export function replayMemory(meta) {
  const ring = Math.ceil(meta.memoryBytes / 65536) * 65536, pages = Math.ceil((ring + 4 * GPU.H_WORDS + GPU.RING_BYTES + GPU.RING_TAIL) / 65536);
  const memory = pages <= 65536 ? new WebAssembly.Memory({ initial: pages, maximum: pages, shared: true })
    : new WebAssembly.Memory({ initial: BigInt(pages), maximum: BigInt(pages), shared: true, address: 'i64' });
  return { memory, ring };
}

const R = Object.fromEntries(Object.entries(GPU).filter(([k]) => k.startsWith('R_')).map(([k, v]) => [v, k.slice(2)]));

// onWindow(): once the prologue is handled; onPresent(window): once a present is handled (window: it is one of the
// capture's frames); shot: the name of a frame read back after the last (GPU_R_MARK "shot <name>"); limit: the seconds
// the back end may take over one record (onWindow, onPresent over one call): past it the replay throws, and says where
// it stands in the ring and in the capture
export async function replay({ memory, ring: at, data, onWindow = async () => {}, onPresent = async () => {}, shot = null, limit = 200 }) {
  const g = new Guest(memory, false), H = at / 4, base = at + 4 * GPU.H_WORDS, SIZE = GPU.RING_BYTES;
  let head = 0;
  const tail = () => { g.refresh(); return Atomics.load(g.i32, H + GPU.H_TAIL) >>> 0; };
  const waitTail = async (t) => { const r = Atomics.waitAsync(g.i32, H + GPU.H_TAIL, t | 0, 20); if (r.async) await r.value; };
  // (empty: every record read, and what it asks of the memory written, or a count could come over bytes put there later)
  const settled = () => { g.refresh(); return Atomics.load(g.i32, H + GPU.H_SETTLED) >>> 0; };
  const drain = async () => { for (let t; (t = settled()) !== head;) { const r = Atomics.waitAsync(g.i32, H + GPU.H_SETTLED, t | 0, 20); if (r.async) await r.value; } };
  const put = async (op, body) => {
    const n = 8 + Math.ceil(body.length / 4) * 4, pos = head % SIZE, skip = pos + n > SIZE ? SIZE - pos : 0;
    for (let t; head + skip + n - (t = tail()) > SIZE;) await waitTail(t);
    g.refresh();
    if (skip) { g.u32[(base + pos) / 4] = GPU.R_WRAP; g.u32[(base + pos) / 4 + 1] = skip; head += skip; }
    const p = base + head % SIZE; g.u32[p / 4] = op; g.u32[p / 4 + 1] = n; g.u8.set(body, p + 8);
    head += n; Atomics.store(g.i32, H + GPU.H_HEAD, head | 0); Atomics.notify(g.i32, H + GPU.H_HEAD);
  };
  let inWindow = false, bytes = [], written = 0, presents = 0, calls = 0, inCall = '';
  const call = async (name, f) => { inCall = name; calls++; await f(); inCall = ''; };
  const run = async () => {
    for (const e of entries(data)) {
      if (e.kind === KIND.WINDOW) { await drain(); inWindow = true; await call('onWindow', onWindow); continue; }
      if (e.kind === KIND.BYTES) { bytes.push(e); continue; }
      if (e.op === GPU.R_WAIT) continue;
      if (bytes.length) { await drain(); g.refresh(); for (const b of bytes) g.u8.set(b.bytes, b.at); bytes = []; }
      // (a present that waited for the display: here it is shown at once, a replay takes the back end's own time)
      let body = e.body; if (e.op === GPU.R_PRESENT && body.length >= 20) { body = new Uint8Array(body); body.fill(0, 16, 20); }   // (a copy: a Buffer's slice() is the same bytes)
      await put(e.op, body); written++;
      if (e.op === GPU.R_PRESENT) { await drain(); presents++; await call('onPresent', () => onPresent(inWindow)); }
    }
    if (shot) await put(GPU.R_MARK, new TextEncoder().encode(`shot ${shot}\0`));
    await drain();
  };
  // the watch: nothing read from the ring, nothing written to it and no call begun for `limit` seconds. (Its timer also
  // keeps Node's event loop going: Atomics.waitAsync alone does not, nor would its own time limit then pass.)
  let watch, last = '', since = performance.now();
  const stopped = new Promise((_, no) => {
    watch = setInterval(() => {
      const t = tail(), now = performance.now(), state = `${t} ${head} ${calls}`;
      if (state !== last) { last = state; since = now; return; }
      if (now - since < limit * 1000) return;
      const p = (base + t % SIZE) / 4;
      no(new Error(`the replay stands still for ${limit} s: ${inCall ? `in ${inCall}` : t === head ? 'the ring is empty' : `the back end is at a record ${R[g.u32[p]] ?? g.u32[p]} of ${g.u32[p + 1]} bytes`}; `
        + `tail ${t}, head ${head}; ${written} of the capture's records written, ${presents} presents handled, ${inWindow ? 'in the window' : 'before the window'}`));
    }, Math.min(1000, limit * 250));
  });
  try { await Promise.race([run(), stopped]); } finally { clearInterval(watch); }
}
