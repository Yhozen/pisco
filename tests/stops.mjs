// SPDX-License-Identifier: GPL-2.0-or-later
// tests/stops.mjs: web/gpu/stops.js, the page's log of long frames (&hitches=, docs/rendering.md#a-long-frame-named),
// with a clock and a timer of the test's own:
//   - a frame's parts add up to it: what the reader waited for, and the page itself for the rest. A pipeline that is made
//     beside the reader (a warm-up's) is no part; nor is what the page does while the reader waits
//   - requests for shader files, and calls for files, that were under way: said beside the sum, only as long as they
//     overlap the frame, two at once counted once; a call told 100 ms after the present is in the line, one that ended
//     before the frame is not
//   - frames under the limit are not said, nor the time before the first present; end() says what is held; at most 1,000
//     frames are kept, and nothing is kept of calls no frame needs
//   - the counts are a frame's own, not the totals; a wait that fails fails for who waits, and is counted
//   - each reader of the GPU ring (ring.js, the one before too) tells its waits: for the app, and for what is owed
import assert from 'node:assert/strict';
import { Stops, covered, lineOf } from '../web/gpu/stops.js';
import { Ring } from '../web/gpu/ring.js'; import { GPU } from '../web/gpu/cmd.gen.js';
let t = 0, timers = [];
const at = (to) => { for (;;) { const next = timers.filter(([when]) => when <= to).sort((a, b) => a[0] - b[0])[0]; if (!next) break; timers.splice(timers.indexOf(next), 1); t = next[0]; next[1](); } t = to; };
const make = (least = 100) => { const said = []; t = 0; timers = []; return { said, s: new Stops({ least, say: (l) => said.push(l), now: () => t, later: (f, ms) => timers.push([t + ms, f]) }) }; };
const tick = () => new Promise((r) => setImmediate(r));
// the reader waits from a to b
const waits = async (s, kind, a, b) => { at(a); let go; const p = s.wait(kind, new Promise((r) => { go = r; })); at(b); go('got'); assert.equal(await p, 'got'); };

assert.equal(covered([{ from: 0, to: 10 }, { from: 5, to: 20 }, { from: 6, to: 8 }, { from: 30, to: 40 }], 2, 35), 23);
assert.equal(covered([], 0, 10), 0);

{ // the sum
  const { s, said } = make(); at(1000); s.present(null, 1000, { pipelines: 40, compute: 0, translated: 7, textures: 5e6 });
  let warm; s.during('shader files', new Promise((r) => { warm = r; }));   // (never ends in the frame)
  await waits(s, 'pipelines', 1010, 1200); s.spent('textures', 12); await waits(s, 'app', 1215, 1300); s.spent('submits', 3); await waits(s, 'pipelines', 1320, 1330);
  at(1400); s.present(1000, 1400, { pipelines: 43, compute: 1, translated: 12, textures: 5e6 + 2 * 1048576 });
  at(1899); assert.deepEqual(said, []); at(1900); assert.equal(said.length, 1);
  const f = s.frames()[0]; assert.deepEqual(f.waits, { pipelines: 200, app: 85, page: 115 });
  assert.equal(Object.values(f.waits).reduce((a, b) => a + b, 0), f.ms);
  assert.equal(said[0], 'gpu: a frame of 400 ms (number 1, at 1.4 s): pipelines 200 ms, the page 115 ms (textures 12 ms, submits 3 ms), the app 85 ms; in it 3 pipelines asked for, 1 compute pipelines asked for, 5 shaders translated, 2.0 MiB of textures sent; meanwhile shader files 400 ms');
  warm();
}
{ // the page's work while the reader waits is no part of the page's own; a wait inside of a wait counts once
  const { s } = make(); s.present(null, 0); let go; const p = s.wait('app', new Promise((r) => { go = r; })); at(50); s.spent('buffers', 20); const q = s.wait('pipelines', Promise.resolve()); at(150); await q; go(); await p;
  s.present(0, 150); s.end(); assert.deepEqual([s.frames()[0].waits, s.frames()[0].own], [{ app: 150, page: 0 }, {}]);
}
{ // files
  const { s, said } = make(); at(1000); s.present(null, 1000);
  s.read({ thread: 3, call: 'read', name: 'before.pak', at: 0, bytes: 4096, from: 700, to: 999 });
  s.read({ thread: 3, call: 'read', name: 'x.ucas', at: 123 * 1048576, bytes: 1048576, from: 900, to: 1300 });
  await waits(s, 'app', 1000, 1400); s.present(1000, 1400); at(1500);
  s.read({ thread: 3, call: 'read', name: 'y.ucas', at: 0, bytes: 100, from: 1200, to: 1350 });   // (told after the present; 100 ms of it beside the other)
  s.read({ thread: 7, call: 'stat', name: 'z.ini', from: 1390, to: 1480 });
  for (const thread of [8, 9, 10]) s.read({ thread, call: 'list', name: 'saves', from: 1000, to: 1000 + thread });
  s.read({ thread: 11, call: 'read', name: 'after.pak', at: 0, bytes: 1, from: 1401, to: 1490 });
  at(1900);
  assert.equal(said[0], 'gpu: a frame of 400 ms (number 1, at 1.4 s): the app 400 ms, the page 0 ms; files: thread 3 350 ms (2 calls, the longest read x.ucas at 123.0 MiB, 1.0 MiB); thread 7 10 ms (stat z.ini); thread 10 10 ms (list saves); thread 9 9 ms (list saves); and 1 more threads');
  at(3000); s.present(2990, 3000); assert.equal(s.calls.length, 0);
}
{ // which frames
  const { s, said } = make(); s.present(null, 5000); at(5099); s.present(5000, 5099); s.end(); assert.deepEqual(said, []);
  s.present(5099, 5199); assert.deepEqual(said, []); s.end(); assert.equal(said.length, 1); at(9000); assert.equal(said.length, 1);   // (once, though its timer comes too)
  for (let i = 0; i < 1100; i++) s.present(i * 200, i * 200 + 200); s.end(); assert.equal(s.frames().length, 1000); assert.equal(s.frames().at(-1).n, 1102);
}
{ // a wait that fails
  const { s } = make(); s.present(null, 0); let no; const p = s.wait('answers', new Promise((_, r) => { no = r; })); at(120); no(new Error('lost')); await assert.rejects(p, /lost/); s.present(0, 200); s.end(); assert.deepEqual(s.frames()[0].waits, { answers: 120, page: 80 });
  let bad; s.during('shader files', new Promise((_, r) => { bad = r; })).catch(() => {}); bad(new Error('x')); await tick(); assert.equal(s.beside.at(-1).to, 120);
}
for (const before of [false, true]) { // the ring's reader: empty at first, then a record whose answer is owed; the next ends the run
  const pages = Math.ceil((4 * GPU.H_WORDS + GPU.RING_BYTES + GPU.RING_TAIL) / 65536), memory = new WebAssembly.Memory({ initial: pages, maximum: pages, shared: true }), i32 = new Int32Array(memory.buffer);
  const ring = new Ring(memory, 0), kinds = [], bytes = GPU.RING_BYTES / 2 + 8; let n = 0;   // (two records are more than the ring: the second waits for the first's answer)
  ring.around = (kind, p) => { kinds.push(kind); return p; };
  const run = ring.run(() => { if (n++) throw new Error('the end'); ring.owe(tick()); }, before);
  const put = () => { const at = i32[GPU.H_HEAD]; i32[GPU.H_WORDS + at / 4] = GPU.R_DRAW; i32[GPU.H_WORDS + at / 4 + 1] = bytes; i32[GPU.H_HEAD] = at + bytes; Atomics.notify(i32, GPU.H_HEAD); };
  put(); put(); await assert.rejects(run, /the end/); assert.deepEqual(kinds, ['app', 'answers'], before ? 'the reader before' : 'the reader');
}
assert.match(lineOf({ n: 1, to: 1, ms: 1, waits: { page: 1 }, own: {}, counts: {}, meanwhile: {}, files: [] }), /the page 1 ms$/);
console.log('a long frame: its parts add up, what went on beside it apart, held for late messages, at most 1,000 kept');
