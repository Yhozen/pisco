// SPDX-License-Identifier: GPL-2.0-or-later
// tests/sent.mjs: web/gpu/sent.js, what a GPU back end sends of buffers in guest memory, with a GPU that is a copy
// of each buffer's bytes as they were written to it (the bytes a write sent, where it sent them):
//   - a buffer not reported (Direct3D 12's) is sent each time work reads it, all of the range read; one of an upload
//     heap, once large ranges of it were sent 4 times, is compared page by page and only the pages that differ are sent
//   - a reported one (GPU_RESOURCE_REPORTED, Direct3D 11's) is sent once; after a report of a write only the blocks
//     the report touched are sent again, and runs of them a few KiB apart go in one write; after any upload the GPU's
//     bytes in the range read are guest memory's
//   - bytes the GPU wrote (held) are never sent over; a dynamic buffer (not write-only) the app has written is
//     compared page by page and only the pages that differ are sent
//   - the account: bytes and writes by kind, a frame each, the first frame apart
//   - the spans a segment reads, merged in place (mergeSpans): the same spans as by a list of pairs sorted and merged
//   - buffers by their addresses (web/gpu/addresses.js): 3,000 made and destroyed in any order, some at the same address,
//     are found as in a plain list looked through one after another
//   - SW_GPU_VERIFY: a write with no report is said once it is still there 6 presents later; a write reported is not,
//     nor one the front end may still report (the app ahead of the back end by a few frames); a write with no report
//     is said too when another slot of the same 4 KiB is written and reported every frame (Direct3D 11's slabs)
const { sentBook, mergeSpans, rangesWith, REPORTED, WRITE_ONLY, UPLOAD } = await import(new URL('../web/gpu/sent.js', import.meta.url));
const { Ring } = await import('../web/gpu/ring.js');
const { sameModule } = await import(new URL('../web/gpu/shadow.js', import.meta.url));
const { Addresses } = await import(new URL('../web/gpu/addresses.js', import.meta.url));
const { leave } = await import(new URL('../web/leave.mjs', import.meta.url));
if (!WebAssembly.validate(sameModule(false))) { console.log(`skip  sent: Node ${process.version} lacks wasm multi-memory (24 has it)`); process.exit(0); }
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; if (fails <= 20) console.log(`FAIL ${what}`); } };

const memory = new WebAssembly.Memory({ initial: 256, maximum: 65536, shared: true });
// the guest's memory as ring.js gives it to the back ends
const g = { buf: memory.buffer, refresh() { this.buf = memory.buffer; }, gp: (a) => a >>> 0 };
const G = new Uint8Array(memory.buffer);
const fill = (r, a, e, seed) => { for (let i = a; i < e; i++) G[r.backing + i] = (i * 2654435761 + seed * 97) >>> 24; };
const make = (book, id, size, flags, backing) => { const r = { id, dim: 0, size, flags, backing, gpu: new Uint8Array(size), writes: 0 }; book.created(r); return r; };

// mergeSpans against pairs sorted and merged: few and many spans, sorted and not, apart, touching and in one another
{
  let seed = 1, bad = 0, merged = 0; const rnd = (n) => (seed = (seed * 1103515245 + 12345) % 2147483648) % n;
  for (let t = 0; t < 3000; t++) {
    const n = t % 7 === 0 ? 200 + rnd(400) : rnd(24), gap = t % 3 ? 0 : 4096, far = [4096, 1 << 20, 2 ** 32][t % 3], pairs = [];
    for (let k = 0; k < n; k++) { const a = 4 * Math.floor(rnd(far) * (far > 2 ** 31 ? 2 : 1) / 4); pairs.push([a, a + 4 * (1 + rnd(200))]); }
    if (t % 5 === 0) pairs.sort((x, y) => x[0] - y[0]);
    const l = [...pairs.flat(), 7, 7], m = mergeSpans(l, 2 * n, gap), want = [];
    for (const [a, e] of [...pairs].sort((x, y) => x[0] - y[0])) { const w = want.at(-1); if (w && a <= w[1] + gap) w[1] = Math.max(w[1], e); else want.push([a, e]); }
    if (want.length < n) merged++;
    if (l.slice(0, m).join() !== want.flat().join() || l.slice(2 * n).join() !== '7,7') bad++;
  }
  check(!bad && merged > 500, `spans merged in place as pairs sorted and merged (${bad} of 3000 lists differ, ${merged} with spans to merge)`);
}

// buffers by their addresses, against a list kept in order: made and destroyed, two at one address, past 2^32
{
  let seed = 7, bad = 0, found = 0, most = 0; const rnd = (n) => (seed = (seed * 1103515245 + 12345) % 2147483648) % n, t = new Addresses(), plain = [];
  const at = (va) => { let e = null; for (const x of plain) if (x[0] <= va) e = x; return e && va < e[1] ? e : null; };
  const base = (k) => (k % 3 ? 65536 * k : 2 ** 40 + 4096 * k);
  for (let k = 0; k < 6000; k++) {
    const kill = k > 3000 ? rnd(4) !== 0 : rnd(4) === 0;
    if (kill && plain.length) { const [x] = plain.splice(rnd(plain.length), 1); if (!t.remove(x[0], x[2])) bad++; }
    else { const va = base(rnd(2500)), size = 256 * (1 + rnd(400)), r = { k }; t.add(va, size, r); const j = plain.findIndex((e) => e[0] > va); plain.splice(j < 0 ? plain.length : j, 0, [va, va + size, r]); }
    most = Math.max(most, plain.length);
    for (let n = 0; n < 4; n++) { const va = base(rnd(2500)) + rnd(110000) - 100, a = at(va), b = t.at(va); if (a) found++; if (a?.[2] !== b?.[2] || a?.[0] !== b?.[0]) bad++; }
  }
  check(!bad && found > 2000 && most > 1024, `buffers found by their addresses as in a plain list (${bad} otherwise, ${found} found, ${most} at once at most)`);
  check(!t.remove(5, {}) && t.at(-1) === null, 'one that is not there is not taken away, and an address before the first is in none');
}

// two buffers' slots of 256 bytes in one slab: one written with no report at frame 2, its neighbours with one each frame
{
  const logged = [], book = sentBook({ memory, wide: false, g, log: (m) => logged.push(m), verify: true, write: (r, off, buf, at, n) => { r.gpu.set(new Uint8Array(buf, at, n), off); } });
  const slab = make(book, 0x40000010, 65536, REPORTED, 12 << 20); fill(slab, 0, 65536, 21); book.reported(slab, 0, 65536);
  for (let f = 0; f < 12; f++) {
    if (f === 2) G[slab.backing + 10] ^= 0x80;
    for (let k = 1; k < 16; k++) { fill(slab, k * 256, k * 256 + 32, 30 + f + k); book.reported(slab, k * 256, 256); }
    book.upload(slab, 0, 4096); book.present();
  }
  check(book.stats.verify.missed === 1 && logged.length === 1 && /byte 10:/.test(logged[0]), `a write with no report beside slots written every frame is said once (${book.stats.verify.missed}: ${logged[0]})`);
}

// An app ahead of the page: it appends to a buffer of 1 MiB, publishes a report of the whole buffer after each piece, and
// a draw of what is there so far; the page runs the records later, a random number behind. What a compare saw of a
// report published before it is not looked at again, and each draw has the bytes written before it. (The places are bytes since the start: past 2^32 too)
for (const [how, place] of [['as it is', (s) => ({ head: () => s.head, at: () => s.at })], ['with no place', () => null], ['with a head too far on', (s) => ({ head: () => s.head + 4000, at: () => s.at })]]) {
  const s = { head: 2 ** 32 - 5000, at: 2 ** 32 - 5000 }, book = sentBook({ memory, wide: false, g, log: () => {}, place: place(s), write: (r, off, buf, at, n) => { r.gpu.set(new Uint8Array(buf, at, n), off); } });
  const size = 1 << 20, r = make(book, 0x40000011, size, REPORTED, 12 << 20), scan = book.copies.scan; let looks = 0, lost = 0, draws = 0, seed = 5;
  book.copies.scan = (...a) => { looks++; return scan(...a); };
  const rnd = (n) => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) % n; }, todo = []; let to = 0, k = 0;
  const app = () => { const n = 256 + 4 * rnd(800); if (to + n > size) return false; fill(r, to, to + n, 40 + ++k); const bytes = G.slice(r.backing + to, r.backing + to + n); todo.push({ op: 'report' }, { op: 'draw', from: to, bytes }); s.head += 32; to += n; return true; };
  const page = () => { const x = todo.shift(); if (x.op === 'report') book.reported(r, 0, size); else { book.upload(r, 0, size); draws++; if (Buffer.compare(r.gpu.subarray(x.from, x.from + x.bytes.length), x.bytes)) lost++; } s.at += 16; };
  fill(r, 0, size, 40); book.reported(r, 0, size); book.upload(r, 0, size);
  for (let more = true; more || todo.length;) { if (more && (todo.length < 2 || rnd(3))) more = app(); else for (let n = 1 + rnd(12); n && todo.length; n--) page(); }
  if (how === 'as it is') check(!lost && draws > 400 && looks < draws && book.stats.seen > draws / 2, `an app ahead of the page: each of ${draws} draws has its bytes (${lost} lost), with ${looks} looks for differences; ${book.stats.seen} reports were seen already`);
  else if (!place(s)) check(!lost && looks > draws && !book.stats.seen, `and ${how}: ${lost} lost, ${looks} looks`);
  else check(lost > 0, `and ${how}, which claims writes not there yet: the test finds ${lost} lost`);
}

// A buffer compared whole once, and then only written a little at a time: what a compare has seen says nothing of a write that is
// reported GiBs of records later. (As 32-bit places, a look 2 GiB back seemed ahead, and each write since was taken for seen: Gothic 1
// Remake's fog had another pass's constants, a yellow screen and a hung GPU.) The places are the ring's own (Ring.here), which wrap
for (const gib of [0.5, 1.9, 2.1, 3.9, 4.1, 6.5]) {
  const ring = Object.assign(Object.create(Ring.prototype), { at: 2 ** 32 - 5000, far: 0, sent: 0, looked: 2 ** 32 - 5000 }); let head = ring.at;
  const book = sentBook({ memory, wide: false, g, log: () => {}, place: { head: () => ring.far + ((head - ring.at) >>> 0), at: () => ring.far }, write: (r, off, buf, at, n) => { r.gpu.set(new Uint8Array(buf, at, n), off); } });
  const size = 1 << 20, r = { id: 1, dim: 0, size, backing: 1 << 20, flags: REPORTED, gpu: new Uint8Array(size) }, mem = new Uint8Array(memory.buffer, r.backing, size); mem.fill(1); book.created(r);
  const pass = (n) => { head = (head + n) >>> 0; ring.here(head); };
  book.reported(r, 0, size); book.upload(r, 0, size); pass(4096);
  for (let left = gib * 2 ** 30; left > 0; left -= 2 ** 26) pass(Math.min(left, 2 ** 26));
  mem.fill(7, 4096, 4240); pass(64); book.reported(r, 4096, 144); book.upload(r, 4096, 4240);
  check(r.gpu[4096] === 7 && r.gpu[4239] === 7, `a write ${gib} GiB of records after the last compare is sent`); book.destroyed(r);
}

// The same with a Direct3D 12 upload heap (GPU_RESOURCE_UPLOAD), written with no report: the app writes pieces around a ring of
// 1 MiB and publishes a list that reads all of it after each; it writes over a piece once the page ran the list that read
// it (a fence), and is some lists ahead most of the time. Then with lists that wait for a fence the CPU signals: the app writes the piece after it published the list
for (const how of ['as it is', 'with no place', 'gated by the CPU', 'gated, and nobody says it']) {
  const s = { head: 2 ** 32 - 5000, at: 2 ** 32 - 5000 }, place = how === 'with no place' ? null : { head: () => s.head, at: () => s.at };
  const book = sentBook({ memory, wide: false, g, log: () => {}, place, write: (r, off, buf, at, n) => { r.gpu.set(new Uint8Array(buf, at, n), off); } });
  const size = 1 << 20, P = 16384, slots = size / P, r = make(book, 5, size, UPLOAD, 12 << 20), scan = book.copies.scan, gated = how.startsWith('gated'); let looks = 0, lost = 0, draws = 0, seed = 9, k = 0;
  book.copies.scan = (c, ga, a, e, eq) => { looks += eq ? e - a : 0; return scan(c, ga, a, e, eq); };
  const rnd = (n) => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) % n; }, todo = [];
  const put = (x) => { for (let i = 0; i < x.n; i++) G[r.backing + x.from + i] = (i * 7 + x.k * 31) & 255; x.bytes = G.slice(r.backing + x.from, r.backing + x.from + x.n); };
  const app = () => { const x = { k: ++k, from: (k % slots) * P, n: 64 + 4 * rnd(P / 4 - 16), bytes: null }; if (!gated) put(x); todo.push(x); s.head += 16; };
  const page = () => { const x = todo.shift(); if (gated) { put(x); if (how === 'gated by the CPU') book.waited(); } book.upload(r, 0, size); draws++; if (Buffer.compare(r.gpu.subarray(x.from, x.from + x.n), x.bytes)) lost++; s.at += 16; };
  for (let j = 0; j < 6; j++) { app(); page(); }
  looks = 0; for (let j = 0; j < 1500 || todo.length;) { if (j < 1500 && todo.length < slots - 1 && rnd(9)) { app(); j++; } else for (let n = 1 + rnd(12); n && todo.length; n--) page(); }
  const each = looks / draws / size;
  if (how === 'as it is') check(!lost && each < 0.5, `an upload heap: each of ${draws} lists has its bytes (${lost} lost), ${each.toFixed(2)} of the heap looked at for each`);
  else if (how === 'gated, and nobody says it') check(lost > 0, `and gated by a fence of the CPU's that the back end does not know of: the test finds ${lost} lost`);
  else check(!lost && each > 0.9, `and ${how}: ${lost} lost, ${each.toFixed(2)} of it looked at for each`);
}

for (const verify of [false, true]) {
  const name = verify ? 'with SW_GPU_VERIFY' : 'plain';
  const logged = [], writes = [];
  const book = sentBook({ memory, wide: false, g, log: (m) => logged.push(m), verify, write: (r, off, buf, at, n) => { r.gpu.set(new Uint8Array(buf, at, n), off); r.writes++; writes.push([r.id, off, n]); } });
  const gpuIs = (r, a, e) => { for (let i = a; i < e; i++) if (r.gpu[i] !== G[r.backing + i]) return false; return true; };

  // Direct3D 12's: sent each time
  const d12 = make(book, 1, 8192, 0, 65536); fill(d12, 0, 8192, 1);
  book.upload(d12, 0, 4096); book.upload(d12, 0, 4096);
  check(d12.writes === 2 && gpuIs(d12, 0, 4096), `${name}: a buffer not reported is sent each time it is read (${d12.writes} writes)`);

  // Direct3D 12's of an upload heap, 1 MiB: whole 4 times, then the pages that differ; what is read is on the GPU
  // whatever the app wrote and the work reads, small ranges too
  { const own = sentBook({ memory, wide: false, g, log() {}, verify, write: (r, off, buf, at, n) => { r.gpu.set(new Uint8Array(buf, at, n), off); r.writes++; } });
    const up = { id: 2, dim: 0, size: 1 << 20, flags: UPLOAD, backing: 14 << 20, gpu: new Uint8Array(1 << 20), writes: 0 }; own.created(up); fill(up, 0, up.size, 21);
    const flip = (a, e) => { for (let i = a; i < e; i++) G[up.backing + i] ^= 0xA5; }, sentOf = (f) => { const was = own.stats.frame.mapped; f(); return own.stats.frame.mapped - was; }, whole = () => own.upload(up, 0, up.size);
    check(sentOf(() => { for (let k = 0; k < 4; k++) whole(); }) === 4 * up.size && !up.shadow, `${name}: an upload heap's is sent whole the first 4 times, with no copy`);
    whole(); check(sentOf(whole) === 0, `${name}: then nothing, as nothing changed`);
    flip(5000, 5004); flip(800000, 800064); const n = sentOf(whole);
    check(n === 2 * 4096 && gpuIs(up, 0, up.size), `${name}: two pages of 256 written: ${n} bytes sent`);
    let seed = 5, bad = 0; const rnd = (n) => (seed = (seed * 1103515245 + 12345) % 2147483648) % n;
    for (let k = 0; k < 400; k++) {
      for (let j = rnd(4); j > 0; j--) { const a = 4 * rnd(260000); flip(a, Math.min(up.size, a + 4 * (1 + rnd(3000)))); }
      const a = 4 * rnd(200000), e = Math.min(up.size, a + 4 * (1 + rnd(k % 2 ? 2000 : 200000))); own.upload(up, a, e); if (!gpuIs(up, a, e)) bad++;
    }
    check(!bad, `${name}: 400 ranges read after writes anywhere are on the GPU (${bad} are not)`);
    const back = { ...up, id: 3, flags: 0, backing: 15 << 20, gpu: new Uint8Array(1 << 20), writes: 0, shadow: null, larges: 0 }; for (let k = 0; k < 9; k++) own.upload(back, 0, back.size);
    check(!back.shadow && back.writes === 9, `${name}: a read back heap's is sent each time (${back.writes} writes)`); }

  // an immutable pool: once
  const pool = make(book, 0x40000001, 1 << 20, REPORTED | WRITE_ONLY, 1 << 20); fill(pool, 0, 1 << 20, 2);
  book.upload(pool, 4096, 1 << 20); const once = pool.writes;
  for (let k = 0; k < 10; k++) book.upload(pool, k * 1000 * 4, 1 << 20);
  check(gpuIs(pool, 0, 1 << 20), `${name}: the pool's bytes are on the GPU`);
  check(pool.writes === once + 1, `${name}: the pool is sent once, and the part read later once (${pool.writes - once} writes after the first)`);
  for (let k = 0; k < 10; k++) book.upload(pool, 0, 1 << 20);
  check(pool.writes === once + 1, `${name}: read again, nothing sent`);

  // a default buffer, a constant ring: written 16 bytes a slot, each reported
  const ring = make(book, 0x40000002, 256 * 1024, REPORTED | WRITE_ONLY, 4 << 20); fill(ring, 0, 256 * 1024, 3);
  book.upload(ring, 0, 256 * 1024); const before = ring.writes;
  for (let s = 0; s < 1024; s += 1) { fill(ring, s * 256, s * 256 + 16, 4 + s); book.reported(ring, s * 256, 16); }
  for (let s = 0; s < 1024; s += 1) book.upload(ring, s * 256, s * 256 + 16);   // (a draw each, merged at a flush as backend.js does: one range here)
  check(gpuIs(ring, 0, 256 * 1024), `${name}: every slot written and reported is on the GPU`);
  check(ring.writes - before <= 1024, `${name}: the ring's slots in ${ring.writes - before} writes`);
  const w0 = ring.writes; book.upload(ring, 0, 256 * 1024);
  check(ring.writes === w0, `${name}: read whole after that: nothing sent`);
  for (let s = 0; s < 1024; s += 2) { fill(ring, s * 256, s * 256 + 16, 9 + s); book.reported(ring, s * 256, 16); }
  const w1 = ring.writes; book.upload(ring, 0, 256 * 1024);
  check(gpuIs(ring, 0, 256 * 1024) && ring.writes - w1 <= 2, `${name}: every other slot written, read whole: in ${ring.writes - w1} writes (runs a few KiB apart in one)`);

  // what the GPU wrote (held) is not sent over
  const uav = make(book, 0x40000003, 16384, REPORTED | WRITE_ONLY, 6 << 20); fill(uav, 0, 16384, 5);
  book.gpuWrote(uav); uav.held = rangesWith([], 4096, 8192); uav.gpu.fill(0xEE, 4096, 8192);
  book.upload(uav, 0, 16384);
  check(gpuIs(uav, 0, 4096) && gpuIs(uav, 8192, 16384) && uav.gpu.subarray(4096, 8192).every((b) => b === 0xEE), `${name}: the GPU's bytes (held) are not sent over, the others are`);
  // the rest of a block the GPU wrote part of goes once, and again only after a report of it; a hold that ends is guest memory's
  {
    const e = make(book, 0x40000020, 4096, REPORTED | WRITE_ONLY, uav.backing + 65536); fill(e, 0, 4096, 5); book.gpuWrote(e);
    e.held = rangesWith(rangesWith(rangesWith([], 36, 64), 100, 200), 600, 1100); for (const [a, z] of e.held) e.gpu.fill(0xEE, a, z);
    const rest = (what) => { let ok = true; for (let i = 0; i < 4096; i++) { const h = e.held.some(([a, z]) => i >= a && i < z); if (e.gpu[i] !== (h ? 0xEE : G[e.backing + i])) ok = false; } check(ok, `${name}: ${what}`); };
    book.upload(e, 0, 4096); rest('the parts beside held bytes are sent'); let w = e.writes;
    book.upload(e, 0, 4096); book.upload(e, 64, 96); check(e.writes === w, `${name}: and are not sent again (${e.writes - w} writes)`);
    fill(e, 64, 96, 6); book.reported(e, 64, 32); book.upload(e, 68, 72); rest('a reported part is sent, and held bytes beside it are not');
    w = e.writes; book.upload(e, 0, 4096); check(e.writes === w, `${name}: once`);
    fill(e, 640, 704, 7); book.reported(e, 640, 64); e.held = [[36, 64], [100, 200], [600, 640], [704, 1100]]; book.upload(e, 0, 4096); rest('bytes the app wrote over held ones are sent');
  }

  // a dynamic buffer: compared page by page once written
  const dyn = make(book, 0x40000004, 1 << 20, REPORTED, 8 << 20); fill(dyn, 0, 1 << 20, 6);
  book.upload(dyn, 0, 1 << 20);
  fill(dyn, 5000, 5064, 7); fill(dyn, 700000, 700064, 8); book.reported(dyn, 0, 1 << 20);
  const sentBefore = book.stats.frame.dynamic; book.upload(dyn, 0, 1 << 20);
  check(gpuIs(dyn, 0, 1 << 20), `${name}: the dynamic buffer's bytes are on the GPU after its report`);
  check(book.stats.frame.dynamic - sentBefore <= 2 * 4096, `${name}: two pages written of 256: ${book.stats.frame.dynamic - sentBefore} bytes sent`);

  // a dynamic buffer streamed (Map with NO_OVERWRITE a vertex at a time, each Unmap reported whole, each draw reading
  // from its vertex to the end) and written and read at random: what is read is on the GPU, and the count of current
  // blocks kept for each group of 64 (r.full, which lets a report or a read pass a group at once) is right
  const stream = make(book, 0x40000007, 1 << 20, REPORTED, 14 << 20); fill(stream, 0, 1 << 20, 13);
  book.upload(stream, 0, 1 << 20);
  let streamOk = true;
  for (let v = 0; v < 512; v++) {
    fill(stream, v * 96, v * 96 + 96, 14 + v); book.reported(stream, 0, 1 << 20);
    book.upload(stream, v * 96, 1 << 20); if (!gpuIs(stream, v * 96, v * 96 + 96)) streamOk = false;
  }
  check(streamOk && gpuIs(stream, 0, 512 * 96), `${name}: a buffer streamed a vertex at a time: each vertex on the GPU when drawn`);
  // (a buffer the GPU wrote is not compared page by page: every read goes by the blocks; ranges often at a group's
  // start, some one block long, some many groups long)
  const blocks = make(book, 0x40000008, 1 << 20, REPORTED | WRITE_ONLY, 2 << 20); fill(blocks, 0, 1 << 20, 15); book.gpuWrote(blocks);
  let seed = 1; const rnd = (n) => { seed = (seed * 1103515245 + 12345) >>> 0; return (seed >>> 8) % n; };
  let randomOk = true;
  for (let k = 0; k < 6000; k++) {
    const a = rnd(64) * 16384 + (rnd(2) ? 0 : rnd(64) * 256 + (rnd(4) ? 0 : rnd(64) * 4));
    const e = Math.min(1 << 20, a + [4, 256, 16384, rnd(1 << 18) + 4][rnd(4)]) & ~3;
    if (rnd(2)) { fill(blocks, a, e, 100 + k); book.reported(blocks, a, e - a); }
    else { book.upload(blocks, a, e); if (!gpuIs(blocks, a, e)) randomOk = false; }
  }
  const m = blocks.sentMap; let fullOk = !!blocks.full;
  for (let gi = 0; fullOk && gi < blocks.full.length; gi++) { let n = 0; for (let b = gi * 64; b < Math.min(m.length, gi * 64 + 64); b++) n += m[b]; if (n !== blocks.full[gi]) fullOk = false; }
  check(randomOk, `${name}: written and read at random 6,000 times: what is read is on the GPU`);
  check(fullOk && blocks.unsent === m.length - m.reduce((x, y) => x + y, 0), `${name}: and the counts of current blocks are right`);

  // copies of views made on the GPU (r.asUniform, backend.js uniformCopy), as a segment does: the app writes, the draws
  // take a copy as it is or make one, then what the segment read is sent. A copy taken has the guest's bytes; one whose
  // view nothing wrote is not made again, though its neighbours in the buffer were written
  const slab = make(book, 0x40000009, 1 << 16, REPORTED, 5 << 20); fill(slab, 0, 1 << 16, 21);
  const views = [[4096, 9000], [16384, 72], [40000, 20000]].map(([from, n]) => ({ from, end: from + n, old: false, bytes: null })); slab.asUniform = new Map(views.map((v, k) => [k, v]));
  const half = () => rnd(1 << 20) >> 19;   // (rnd's low bits repeat soon)
  let copyOk = true, copies = 0, asked = 0;
  for (let k = 0; k < 2000; k++) {
    if (half()) { const a = rnd(1 << 14) * 4, e = Math.min(1 << 16, a + 4 + rnd(64) * 4); fill(slab, a, e, 3000 + k); book.reported(slab, a, e - a); }
    const taken = views.filter(half), fresh = taken.filter((c) => !c.bytes || c.old || !book.current(slab, c.from, c.end - c.from));
    if (half()) book.upload(slab, rnd(1 << 13) * 4, 1 << 16);
    for (const c of taken) book.upload(slab, c.from, c.end);
    for (const c of fresh) { c.bytes = G.slice(slab.backing + c.from, slab.backing + c.end); c.old = false; copies++; }
    for (const c of taken) { asked++; if (Buffer.compare(c.bytes, G.subarray(slab.backing + c.from, slab.backing + c.end))) copyOk = false; }
  }
  check(copyOk, `${name}: copies of three views over 2,000 segments: each taken has the bytes the app wrote last`);
  const still = views[1]; book.upload(slab, 0, 1 << 16); still.old = false; fill(slab, 0, 256, 9999); book.reported(slab, 0, 256); book.upload(slab, 0, 256);
  check(copies * 3 < asked && !still.old && book.current(slab, still.from, 72), `${name}: and a copy is kept while only its neighbours are written (${copies} made for ${asked} asked)`);

  // the account
  const f = book.stats.frame; book.present();
  check(book.stats.frames === 1 && book.stats.first === f && f.mapped === 8192 && f.static > 0 && f.dynamic > 0 && f.writes === writes.length, `${name}: the first frame's account (${JSON.stringify(f)})`);
  book.upload(d12, 0, 8192); book.present();
  check(book.stats.last.bytes === 8192 && book.stats.last.writes === 1 && /gpu sent: 2 frames; the first .* KiB, then 8\.0 KiB a frame \(.*mapped 8\.0/.test(book.line()), `${name}: the second frame's account: ${book.line()}`);

  // SW_GPU_VERIFY
  if (verify) {
    const once = make(book, 0x40000005, 4096, REPORTED, 10 << 20); fill(once, 0, 4096, 11);
    book.upload(once, 0, 4096);
    G[once.backing + 100] ^= 0xFF;   // (written with no Map)
    for (let k = 0; k < 8; k++) { book.upload(once, 0, 4096); book.present(); }
    check(book.stats.verify.missed === 1 && logged.some((m) => /SW_GPU_VERIFY: buffer 1073741829 \(dynamic\), byte 100: .* no write of it reported \(Unmap\)/.test(m)), `${name}: a write with no report is said (${logged.join('; ')})`);
    // written, then reported within a few presents (the app ahead): not said
    const ahead = make(book, 0x40000006, 4096, REPORTED, 12 << 20); fill(ahead, 0, 4096, 12);
    book.upload(ahead, 0, 4096); G[ahead.backing + 200] ^= 0xFF;
    for (let k = 0; k < 3; k++) { book.upload(ahead, 0, 4096); book.present(); }
    book.reported(ahead, 0, 4096);
    for (let k = 0; k < 8; k++) { book.upload(ahead, 0, 4096); book.present(); }
    check(book.stats.verify.missed === 1, `${name}: a write reported 3 presents later is not said (${book.stats.verify.missed} said)`);
    check(gpuIs(ahead, 0, 4096), `${name}: and is on the GPU after its report`);
  } else check(!logged.some((m) => /SW_GPU_VERIFY/.test(m)), `${name}: nothing said`);
}
console.log(`${checks - fails} of ${checks} checks`);
console.log(fails ? 'FAIL' : 'PASS');
leave(fails ? 1 : 0);
