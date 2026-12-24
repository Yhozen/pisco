// SPDX-License-Identifier: GPL-2.0-or-later
// Copies of what the back end sent of a buffer (backend.js `changed`), compared with guest memory to find the 4 KiB
// pages the app changed since. The compare is a small wasm module with SIMD: it reads the guest's memory (imported,
// 32- or 64-bit as the app's is) and its own, which holds the copies, 64 bytes a turn. Node 26 on an M1, a MiB of
// equal bytes in 4 KiB pages: 0.029 ms (0.035 with a 64-bit guest), where a loop over 32-bit words in JS took 0.15
// to 0.33 (0.58). Where the engine has no multi-memory or SIMD, the copies are Uint32Arrays and the loop is JS.
//
// shadows(memory, wide) -> { alloc(size), free(c), same(c, ga, a, e), scan(c, ga, a, e, eq), keep(c, ga, a, e),
// put(c, a, bytes), bytes(c, a, e), buffer(c), from(c) }: a copy of `size` bytes, zeros; whether guest bytes [ga + a, ga + e) equal the
// copy's [a, e); where in [a, e) the first 4 KiB page (pages start at multiples of 4096, the first and last may be
// part of one) whose sameness is not eq begins (eq true: the first that differs), e if none; copy them in; put other bytes in at a;
// the copy's [a, e) (a view); buffer(c), from(c): the ArrayBuffer the copy is in, and where (for writeBuffer, no view made). a and e are multiples of 4, ga a guest address as g.gp() gives it.
// (vkQuake compares 2.8 MB a frame to send 12 KB: a call a page, 690 a frame, was 13 % of the page's time)

// the module's bytes: same(g, s, n) -> 1 if guest [g, g + n) equals [s, s + n) of memory 1, n a multiple of 4;
// scan(g, s, a, e, eq) -> the first page start p in [a, e) where same(g + p, s + p, page end - p) is not eq, else e;
// take(g, s, n): guest [g, g + n) copied to [s, s + n) of memory 1
export function sameModule(wide) {
  const u = (v) => { v = BigInt(v); const o = []; do { let b = Number(v & 0x7fn); v >>= 7n; if (v) b |= 0x80; o.push(b); } while (v); return o; };
  const s = (v) => { const o = []; for (;;) { const b = v & 0x7f; v >>= 7; if ((v === 0 && !(b & 0x40)) || (v === -1 && (b & 0x40))) { o.push(b); return o; } o.push(b | 0x80); } };
  const str = (t) => [...u(t.length), ...new TextEncoder().encode(t)];
  const sec = (id, body) => [id, ...u(body.length), ...body];
  const vec = (items) => [...u(items.length), ...items.flat()];
  const G = 0, S = 1, N = 2, I = 3;   // the locals: the three parameters, then i
  const get = (l) => [0x20, l], set = (l) => [0x21, l], i32 = (v) => [0x41, ...s(v)];
  const ga = [...get(G), ...get(I), ...(wide ? [0xad, 0x7c] : [0x6a])];   // g + i (i64.extend_i32_u, i64.add)
  const sa = [...get(S), ...get(I), 0x6a];
  const mem = (idx, align, off) => (idx ? [align | 0x40, ...u(idx), ...u(off)] : [align, ...u(off)]);   // memarg
  const xor16 = (off) => [...ga, 0xfd, 0x00, ...mem(0, 4, off), ...sa, 0xfd, 0x00, ...mem(1, 4, off), 0xfd, 0x51];
  const differ = [0x04, 0x40, ...i32(0), 0x0f, 0x0b];   // if: return 0
  const body = [
    1, 1, 0x7f,
    0x02, 0x40, 0x03, 0x40,   // 64 bytes a turn: the four v128 xors or'd, any lane set
    ...get(I), ...i32(64), 0x6a, ...get(N), 0x4b, 0x0d, 1,
    ...xor16(0), ...xor16(16), 0xfd, 0x50, ...xor16(32), 0xfd, 0x50, ...xor16(48), 0xfd, 0x50, 0xfd, 0x53, ...differ,
    ...get(I), ...i32(64), 0x6a, ...set(I), 0x0c, 0, 0x0b, 0x0b,
    0x02, 0x40, 0x03, 0x40,   // the rest a word a turn
    ...get(I), ...get(N), 0x4f, 0x0d, 1,
    ...ga, 0x28, ...mem(0, 2, 0), ...sa, 0x28, ...mem(1, 2, 0), 0x47, ...differ,
    ...get(I), ...i32(4), 0x6a, ...set(I), 0x0c, 0, 0x0b, 0x0b,
    ...i32(1), 0x0b,
  ];
  // the guest's memory as the JS API makes it (memory64.mjs appMemory): shared, at most 4 GiB or 16 GiB
  const guest = [0x02, wide ? 0x07 : 0x03, ...u(0), ...u(wide ? 262144 : 65536)];
  // scan's locals: g, s, a, e, eq, then the page's end
  const A = 2, E = 3, EQ = 4, PE = 5;
  const scan = [
    1, 1, 0x7f,
    0x03, 0x40,
    ...get(A), ...get(E), 0x4f, 0x04, 0x40, ...get(E), 0x0f, 0x0b,   // a >= e: e
    ...get(A), ...i32(-4096), 0x71, ...i32(4096), 0x6a, 0x22, PE, ...get(E), ...get(PE), ...get(E), 0x49, 0x1b, ...set(PE),
    ...get(G), ...get(A), ...(wide ? [0xad, 0x7c] : [0x6a]), ...get(S), ...get(A), 0x6a, ...get(PE), ...get(A), 0x6b, 0x10, 0,
    ...get(EQ), 0x47, 0x04, 0x40, ...get(A), 0x0f, 0x0b,
    ...get(PE), ...set(A), 0x0c, 0, 0x0b,
    ...get(E), 0x0b,
  ];
  const take = [0, ...get(1), ...get(0), ...get(2), 0xfc, 0x0a, 1, 0, 0x0b];   // memory.copy, to memory 1 from memory 0
  const gt = wide ? 0x7e : 0x7f;
  return new Uint8Array([0x00, 0x61, 0x73, 0x6d, 1, 0, 0, 0,
    ...sec(1, vec([[0x60, 3, gt, 0x7f, 0x7f, 1, 0x7f], [0x60, 5, gt, 0x7f, 0x7f, 0x7f, 0x7f, 1, 0x7f], [0x60, 3, gt, 0x7f, 0x7f, 0]])),
    ...sec(2, vec([[...str('m'), ...str('g'), ...guest]])),
    ...sec(3, vec([[0], [1], [2]])),
    ...sec(5, vec([[0x00, ...u(0)]])),
    ...sec(7, vec([[...str('same'), 0x00, 0], [...str('scan'), 0x00, 1], [...str('take'), 0x00, 2], [...str('s'), 0x02, 1]])),
    ...sec(10, vec([[...u(body.length), ...body], [...u(scan.length), ...scan], [...u(take.length), ...take]])),
  ]);
}

export function shadows(memory, wide, log = () => {}) {
  let inst = null;
  try { inst = new WebAssembly.Instance(new WebAssembly.Module(sameModule(wide)), { m: { g: memory } }); }
  catch (e) { log(`gpu: the page compare in JS (${e.message})`); }
  // scan from same, for the copies in JS
  const scanBy = (same) => (c, ga, a, e, eq) => {
    for (let p = a; p < e;) { const pe = Math.min(e, p - p % 4096 + 4096); if (same(c, ga, p, pe) !== eq) return p; p = pe; }
    return e;
  };
  if (!inst) {
    const same = (c, ga, a, e) => { const w = new Uint32Array(memory.buffer, ga, c.length); for (let k = a >> 2; k < e >> 2; k++) if (w[k] !== c[k]) return false; return true; };
    return {
      alloc: (size) => new Uint32Array(Math.ceil(size / 4)),
      free() {},
      same, scan: scanBy(same),
      keep(c, ga, a, e) { c.set(new Uint32Array(memory.buffer, ga + a, (e - a) >> 2), a >> 2); },
      put(c, a, b) { new Uint8Array(c.buffer, c.byteOffset + a, b.length).set(b); },
      bytes: (c, a, e) => new Uint8Array(c.buffer, c.byteOffset + a, e - a),
      buffer: (c) => c.buffer, from: (c) => c.byteOffset,
    };
  }
  const { same, scan, take, s: own } = inst.exports;
  // the copies' room, first fit, in multiples of 64 bytes: [at, size], by address
  let room = [];
  const alloc = (size) => {
    const n = Math.ceil(size / 64) * 64;
    let k = room.findIndex(([, m]) => m >= n);
    if (k < 0) {
      const end = own.buffer.byteLength, last = room.at(-1), from = last && last[0] + last[1] === end ? last[0] : end;
      own.grow(Math.ceil((from + n - end) / 65536));
      if (last && from === last[0]) last[1] = own.buffer.byteLength - from; else room.push([from, own.buffer.byteLength - from]);
      k = room.length - 1;
    }
    const [at, m] = room[k];
    if (m === n) room.splice(k, 1); else room[k] = [at + n, m - n];
    new Uint8Array(own.buffer, at, n).fill(0);
    return { at, n };
  };
  const free = (c) => {
    let k = room.findIndex(([at]) => at > c.at); if (k < 0) k = room.length;
    room.splice(k, 0, [c.at, c.n]);
    const join = (i) => { if (i >= 0 && i + 1 < room.length && room[i][0] + room[i][1] === room[i + 1][0]) { room[i][1] += room[i + 1][1]; room.splice(i + 1, 1); } };
    join(k); join(k - 1);
  };
  return {
    alloc, free,
    same: (c, ga, a, e) => same(wide ? BigInt(ga + a) : ga + a, c.at + a, e - a) === 1,
    scan: (c, ga, a, e, eq) => scan(wide ? BigInt(ga) : ga, c.at, a, e, eq ? 1 : 0),
    keep(c, ga, a, e) { take(wide ? BigInt(ga + a) : ga + a, c.at + a, e - a); },
    put(c, a, b) { new Uint8Array(own.buffer, c.at + a, b.length).set(b); },
    bytes: (c, a, e) => new Uint8Array(own.buffer, c.at + a, e - a),
    buffer: () => own.buffer, from: (c) => c.at,
  };
}
