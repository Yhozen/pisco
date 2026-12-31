// SPDX-License-Identifier: GPL-2.0-or-later
// The sets of descriptors that pipelines have had, found again by their words (backend.js recall): a small wasm module with
// SIMD, over guest memory and one of its own, which holds the sets.
//
// An app of Direct3D 12's copies the descriptors of each draw to a new place in its heap: that a table is elsewhere says
// nothing, and the same ones come back each frame. Unreal Engine 5's 2,100 dispatches and 1,200 draws a frame have 56,000
// bindings; looking at the eight words of each in JS was a quarter of the page's work. Here a set of 24 takes 0.1 us.
//
// descriptors(memory, wide) -> null (the engine has no SIMD or multi-memory), or
//   { room(tables, of), words(), find(at, n, seed), add(at, n, index), full(), turn() }
//   room(t, of): a place for n descriptors of t tables, of: [table, byte offset in it] of each: { at, bases }, null: no more
//   words(): Uint32Array of its memory: the address of table k at bases / 4 + 2 * k, low word and high
//   find(at, n, seed): the index a set of these words was added with, + OLD if it is one of the older; -1: none
//   add(at, n, index): the words find last looked for are a set from now on
//   full(): there is no room for another; turn(): the sets become the older ones, and those that were go
export const OLD = 0x40000000;
// its memory: what find reads (0: the hash, 4 and 8: the two tables), the words it last looked for, the places (room), two
// tables of hashes and two times the sets: each its place `at`, its index, 8 bytes free, then its words
const WORDS = 16, PLACES = 1 << 17, TABLES = 8 << 20, SLOTS = 32768, SETS = (8 << 20) + (512 << 10), EACH = 15 << 20, PAGES = (SETS + 2 * EACH) / 65536;

export function findModule(wide) {
  const u = (v) => { v = BigInt(v); const o = []; do { let b = Number(v & 0x7fn); v >>= 7n; if (v) b |= 0x80; o.push(b); } while (v); return o; };
  const s = (v) => { const o = []; for (;;) { const b = v & 0x7f; v >>= 7; if ((v === 0 && !(b & 0x40)) || (v === -1 && (b & 0x40))) { o.push(b); return o; } o.push(b | 0x80); } };
  const str = (t) => [...u(t.length), ...new TextEncoder().encode(t)], sec = (id, body) => [id, ...u(body.length), ...body], vec = (items) => [...u(items.length), ...items.flat()];
  const AT = 0, N = 1, H = 2, E = 3, TO = 4, END = 5, S = 6, R = 7, T = 8, K = 9, G = 10, A = 11, B = 12, M = 13;   // the locals: the three parameters (the seed is the hash's start), then its own
  const get = (l) => [0x20, l], set = (l) => [0x21, l], tee = (l) => [0x22, l], i32 = (v) => [0x41, ...s(v | 0)];
  const guest = (off) => [2, ...u(off)], own = (align, off) => [align | 0x40, 1, ...u(off)];
  const add = 0x6a, mul = 0x6c, shl = 0x74, shr = 0x76, and = 0x71, xor = 0x73, load = (off) => [0x28, ...own(2, off)], v128 = (m) => [0xfd, 0x00, ...m], keep = (m) => [0xfd, 0x0b, ...m];
  const vxor = [0xfd, 0x51], vor = [0xfd, 0x50], vmul = [0xfd, 0xb5, 0x01], any = [0xfd, 0x53], turn = [0xfd, 0x0d, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 0, 1, 2, 3];   // (turn: of the vector with itself, its lanes moved on by one)
  const mix = [...vxor, ...i32(0x9E3779B1), 0xfd, 0x11, ...vmul, ...tee(M), ...get(M), ...i32(15), 0xfd, 0xad, 0x01, ...vxor, ...tee(M), ...get(M), ...turn, ...set(M)];   // M, a vector -> M
  const lane = (k) => [...get(M), 0xfd, 0x1b, k];
  const body = [
    4, 7, 0x7f, 1, wide ? 0x7e : 0x7f, 3, 0x7b, 0, 0x7f,
    ...get(H), 0xfd, 0x11, ...set(M), ...get(AT), ...set(E), ...i32(WORDS), ...set(TO), ...get(N), ...i32(5), shl, ...i32(WORDS), add, ...set(END),
    0x02, 0x40, 0x03, 0x40,   // each: read, kept, and in the hash
    ...get(TO), ...get(END), 0x4f, 0x0d, 1,
    ...get(E), ...load(4), ...(wide ? [0x29, ...own(3, 0)] : load(0)), ...get(E), ...load(0), ...(wide ? [0xad, 0x7c] : [add]), ...set(G),
    ...get(TO), ...get(G), ...v128(guest(0)), ...tee(A), ...keep(own(2, 0)), ...get(TO), ...get(G), ...v128(guest(16)), ...tee(B), ...keep(own(2, 16)),
    ...get(M), ...get(A), ...mix, ...get(M), ...get(B), ...mix,
    ...get(E), ...i32(8), add, ...set(E), ...get(TO), ...i32(32), add, ...set(TO), 0x0c, 0, 0x0b, 0x0b,
    ...lane(0), ...i32(0x85EBCA6B), mul, ...lane(1), xor, ...i32(0xC2B2AE35), mul, ...lane(2), xor, ...i32(0x9E3779B1), mul, ...lane(3), xor, ...tee(H), ...get(H), ...i32(15), shr, xor, ...i32(1), 0x72, ...set(H),
    ...i32(0), ...get(H), 0x36, ...own(2, 0),
    0x03, 0x40,   // K: 0 the newer table, 4 the older
    ...get(K), ...load(4), ...set(T), ...get(H), ...i32(SLOTS - 1), and, ...set(S),
    0x02, 0x40, 0x03, 0x40,   // each place from the hash's on, until one is free
    ...get(T), ...get(S), ...i32(3), shl, add, ...tee(E), ...load(0), ...tee(R), 0x45, 0x0d, 1,
    ...get(R), ...get(H), 0x46, 0x04, 0x40,
    ...get(E), ...load(4), ...tee(R), ...load(0), ...get(AT), 0x46, 0x04, 0x40,
    ...i32(WORDS), ...set(TO), ...get(R), ...set(E),
    0x02, 0x40, 0x03, 0x40,   // the same words?
    ...get(TO), ...get(END), 0x4f, 0x04, 0x40, ...get(R), ...load(4), ...get(K), ...i32(28), shl, 0x72, 0x0f, 0x0b,
    ...get(E), ...v128(own(2, 16)), ...get(TO), ...v128(own(2, 0)), ...vxor, ...get(E), ...v128(own(2, 32)), ...get(TO), ...v128(own(2, 16)), ...vxor, ...vor, ...any, 0x0d, 1,
    ...get(E), ...i32(32), add, ...set(E), ...get(TO), ...i32(32), add, ...set(TO), 0x0c, 0, 0x0b, 0x0b,
    0x0b, 0x0b,
    ...get(S), ...i32(1), add, ...i32(SLOTS - 1), and, ...set(S), 0x0c, 0, 0x0b, 0x0b,
    ...get(K), 0x04, 0x40, ...i32(-1), 0x0f, 0x0b, ...i32(4), ...set(K), 0x0c, 0,
    0x0b, 0x00, 0x0b,
  ];
  // (the guest's memory as the JS API makes it, memory64.mjs appMemory: shared, at most 4 GiB or 16 GiB)
  return new Uint8Array([0x00, 0x61, 0x73, 0x6d, 1, 0, 0, 0,
    ...sec(1, vec([[0x60, 3, 0x7f, 0x7f, 0x7f, 1, 0x7f]])),
    ...sec(2, vec([[...str('m'), ...str('g'), 0x02, wide ? 0x07 : 0x03, ...u(0), ...u(wide ? 262144 : 65536)]])),
    ...sec(3, vec([[0]])), ...sec(5, vec([[0x00, ...u(PAGES)]])),
    ...sec(7, vec([[...str('find'), 0x00, 0], [...str('s'), 0x02, 1]])),
    ...sec(10, vec([[...u(body.length), ...body]])),
  ]);
}

export function descriptors(memory, wide, log = () => {}) {
  let inst; try { inst = new WebAssembly.Instance(new WebAssembly.Module(findModule(wide)), { m: { g: memory } }); } catch (e) { log(`gpu: descriptors looked at in JS (${e.message})`); return null; }
  const { find, s: own } = inst.exports, w = new Uint32Array(own.buffer); let places = PLACES, half = 0, top = SETS, many = 0;
  const tables = () => { w[1] = TABLES + half * 8 * SLOTS; w[2] = TABLES + (1 - half) * 8 * SLOTS; }; tables();
  return {
    find, words: () => w, full: () => many >= SLOTS / 2 || top + 65536 > SETS + (half + 1) * EACH,
    room(t, of) {
      const bases = places, at = places + 8 * t, end = at + 8 * of.length; if (end > TABLES || 32 * of.length > PLACES - WORDS) return null;
      places = end; of.forEach(([j, off], k) => { w[at / 4 + 2 * k] = off; w[at / 4 + 2 * k + 1] = bases + 8 * j; }); return { at, bases };
    },
    add(at, n, index) {
      const to = top / 4, table = w[1] / 4; w[to] = at; w[to + 1] = index; w.copyWithin(to + 4, WORDS / 4, WORDS / 4 + 8 * n); top += 16 + 32 * n; many++;
      let i = w[0] & SLOTS - 1; while (w[table + 2 * i]) i = i + 1 & SLOTS - 1; w[table + 2 * i + 1] = 4 * to; w[table + 2 * i] = w[0];
    },
    turn() { half = 1 - half; tables(); w.fill(0, w[1] / 4, w[1] / 4 + 2 * SLOTS); top = SETS + half * EACH; many = 0; },
  };
}
