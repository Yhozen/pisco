// SPDX-License-Identifier: GPL-2.0-or-later
// tests/shadow.mjs: web/gpu/shadow.js, the copies backend.js keeps of large mapped Vulkan buffers and compares with
// guest memory. With a 32-bit and a 64-bit shared guest memory, through its wasm module and through its JS loop (made
// to fall back by a memory that is not a WebAssembly.Memory):
//   - a new copy is zeros; one kept is equal to the guest's bytes over any range of words in it
//   - a byte changed anywhere in a 4 KiB page (its first and last, the 64-byte turns' edges, the words after them) is
//     seen, and only in the ranges that hold it; -0 against +0 is a difference
//   - put and bytes write and read the copy itself; keeping one copy leaves the others alone
//   - scan finds the same runs of pages that differ as a loop of same over each page (backend.js `changed` before
//     it), over ranges that start and end inside a page, with no change, one, or several, at a page's edges among them
//   - copies freed and made again (wasm): zeros again, never overlapping a live one, the room joined again
const { shadows, sameModule } = await import(new URL('../web/gpu/shadow.js', import.meta.url));
const { leave } = await import(new URL('../web/leave.mjs', import.meta.url));
if (!WebAssembly.validate(sameModule(false)) || !WebAssembly.validate(sameModule(true))) { console.log(`skip  shadow: Node ${process.version} lacks wasm multi-memory or Memory64 (24 has both)`); process.exit(0); }
let fails = 0, checks = 0;
const check = (ok, what) => { checks++; if (!ok) { fails++; if (fails <= 20) console.log(`FAIL ${what}`); } };

for (const wide of [false, true]) {
  check(WebAssembly.validate(sameModule(wide)), `${wide ? 64 : 32}-bit: the module is valid`);
  for (const fallback of [false, true]) {
    const name = `${wide ? 64 : 32}-bit ${fallback ? 'JS' : 'wasm'}`;
    const memory = wide ? new WebAssembly.Memory({ initial: 64n, maximum: 262144n, shared: true, address: 'i64' }) : new WebAssembly.Memory({ initial: 64, maximum: 65536, shared: true });
    const logged = [];
    const sh = shadows(fallback ? { buffer: memory.buffer } : memory, wide, (m) => logged.push(m));
    check(fallback === (logged.length === 1), `${name}: ${fallback ? 'says it falls back' : 'no fallback'} (${logged.join('; ')})`);
    const G = new Uint8Array(memory.buffer), ga = 8192, N = 300000;
    for (let i = 0; i < N; i++) G[ga + i] = (i * 2654435761) >>> 24;
    const c = sh.alloc(N), other = sh.alloc(70000);
    check(!sh.same(c, ga, 0, 4096), `${name}: a new copy is not the guest's bytes`);
    check(sh.bytes(c, 0, N).every((b) => b === 0), `${name}: a new copy is zeros`);
    sh.keep(c, ga, 0, N);
    for (const [a, e] of [[0, 4], [0, 4096], [4096, 8192], [100, 164], [60, 132], [0, N], [N - 4, N]]) check(sh.same(c, ga, a, e), `${name}: kept, equal over [${a}, ${e})`);
    check(sh.bytes(other, 0, 70000).every((b) => b === 0), `${name}: keeping one copy leaves another alone`);
    for (const at of [0, 3, 63, 64, 127, 128, 4032, 4092, 4095, 4096, 4100, 8191, N - 1]) {
      G[ga + at] ^= 0x80;
      const p = at - at % 4096, e = Math.min(N, p + 4096), w = at - at % 4;
      check(!sh.same(c, ga, p, e), `${name}: a byte at ${at} differs in its page`);
      check(!sh.same(c, ga, w, w + 4), `${name}: a byte at ${at} differs in its word`);
      if (p) check(sh.same(c, ga, 0, p), `${name}: a byte at ${at}, the pages before are equal`);
      if (e < N) check(sh.same(c, ga, e, N), `${name}: a byte at ${at}, the pages after are equal`);
      sh.keep(c, ga, p, e);
      check(sh.same(c, ga, p, e), `${name}: a byte at ${at}, kept again`);
    }
    // scan against a loop of same over each page
    const runsScan = (a, e) => { const o = []; for (let p = a; p < e;) { const x = sh.scan(c, ga, p, e, true); if (x >= e) break; p = sh.scan(c, ga, x, e, false); o.push([x, p]); } return o; };
    const runsSame = (a, e) => {
      const o = []; let run = -1;
      for (let p = a - a % 4096; p < e; p += 4096) {
        const x = Math.max(a, p), y = Math.min(e, p + 4096);
        if (!sh.same(c, ga, x, y)) { if (run < 0) run = x; } else if (run >= 0) { o.push([run, x]); run = -1; }
      }
      if (run >= 0) o.push([run, e]);
      return o;
    };
    let scans = 0, changedRuns = 0, scanBad = 0;
    for (let t = 0; t < 600; t++) {
      sh.keep(c, ga, 0, N);
      const edges = [0, 4092, 4096, 8188, 8192, N - 4];
      for (let j = 0; j < t % 5; j++) G[ga + (t % 3 ? (t * 7919 + j * 104729) % N : edges[(t + j) % edges.length])] ^= 1 + j;
      const a = ((t * 3001) % N) & ~3, e = Math.max(a, (N - (t * 1709) % 90000) & ~3);
      const x = JSON.stringify(runsScan(a, e)), y = JSON.stringify(runsSame(a, e));
      scans++; if (y !== '[]') changedRuns++;
      if (x !== y && ++scanBad <= 3) console.log(`  [${a}, ${e}): scan ${x}, same ${y}`);
    }
    check(!scanBad && changedRuns > 100, `${name}: scan, the runs of a loop of same (${scans} ranges, ${changedRuns} with changes, ${scanBad} differ)`);
    check(sh.scan(c, ga, 100, 100, true) === 100 && sh.scan(c, ga, 100, 100, false) === 100, `${name}: scan of an empty range: its end`);
    sh.keep(c, ga, 0, N);
    new Float32Array(memory.buffer, ga, 1)[0] = -0; sh.put(c, 0, new Uint8Array(new Float32Array([0]).buffer));
    check(!sh.same(c, ga, 0, 4), `${name}: -0 against +0 differs`);
    sh.put(c, 8, new Uint8Array([1, 2, 3, 4]));
    check(sh.bytes(c, 8, 12).join() === '1,2,3,4', `${name}: put then bytes`);
    if (!fallback) {
      const a = sh.alloc(64), b = sh.alloc(1 << 20);
      sh.free(c); sh.free(a);
      const d = sh.alloc(N);
      check(sh.bytes(d, 0, N).every((x) => x === 0), `${name}: made again over freed room, zeros`);
      const live = [d, other, b].map((x) => [x.at, x.at + x.n]).sort((x, y) => x[0] - y[0]);
      for (let i = 1; i < live.length; i++) check(live[i][0] >= live[i - 1][1], `${name}: copies do not overlap`);
      sh.free(d); sh.free(other); sh.free(b);
      check(sh.alloc(8 << 20).at === 0, `${name}: freed room joined: a large copy starts at 0`);
    }
  }
}
console.log(fails ? `shadow: ${fails} of ${checks} checks failed` : `shadow: ${checks} checks passed`);
leave(fails ? 1 : 0);
