// SPDX-License-Identifier: GPL-2.0-or-later
// tests/page-reads.sh's first part: web/browser/ahead.js in Node, its two halves apart, with no browser.
// The page's half, with a fetch of this test's: a piece with its hash is given; one with a wrong byte, cut short, from
// a server that sends the whole file, of a file of another size, or that fails is not; one request at a time; none for
// a piece that is not wanted any more. The app's thread's half, with reads in 64 KB: a file read without a pause has
// nothing asked for; one read with pauses waits for its first two pieces only; twenty of them in turn have no piece
// asked for twice, and no more than 16 at once, in 16 buffers; a piece without a hash in the list is not asked for.
import crypto from 'node:crypto';
import { aheadOfReads, fetchAhead } from '../web/browser/ahead.js';
import { leave } from '../web/leave.mjs';
let failed = 0; const ok = (what, good, got = '') => { if (!good) { failed = 1; console.log(`FAIL ${what}: ${got}`); } };
const M = 1 << 20, HERE = 1, NONE = 2, LEFT = 3; globalThis.location = { href: 'http://h/browser/' };

{ // the page
  const file = crypto.randomBytes(6 * M + 10), sha = (b) => crypto.createHash('sha256').update(b).digest('hex'), asked = []; let now = 0, most = 0, bytes = 0;
  const answers = { good: (b) => b, wrong: (b) => { const c = Buffer.from(b); c[77] ^= 1; return c; }, short: (b) => b.subarray(0, 1000) };
  globalThis.fetch = async (url, { headers }) => {
    const [, how] = url.split('/f/'), [a, b] = headers.Range.slice(6).split('-').map(Number); asked.push(`${how} ${a / M}`); most = Math.max(most, ++now); await new Promise((r) => setTimeout(r, 2)); now--;
    if (how === 'down') throw new Error('no network');
    return new Response((answers[how] ?? answers.good)(how === 'whole' ? file : file.subarray(a, b + 1)), { status: how === 'whole' ? 200 : 206, headers: { 'Content-Range': `bytes ${a}-${b}/${how === 'other' ? 5 * M : file.length}` } });
  };
  const item = (how, i, hashed = true) => { const len = Math.min(M, file.length - i * M); return { url: `http://h/f/${how}`, from: i * M, size: file.length, hash: hashed ? sha(file.subarray(i * M, i * M + len)) : null, state: new Int32Array(new SharedArrayBuffer(4)), bytes: new Uint8Array(new SharedArrayBuffer(M), 0, len) }; };
  const list = [item('good', 0), item('good', 6), item('good', 1, false), item('wrong', 2), item('short', 2), item('short', 2, false), item('whole', 2), item('other', 2), item('down', 2), item('good', 3), item('good', 4)], left = list[9];
  left.state[0] = LEFT; const read = fetchAhead((n) => { bytes += n; }); read(list.slice(0, 5)); read(list.slice(5));
  for (let i = 0; i < 500 && list.at(-1).state[0] !== HERE; i++) await new Promise((r) => setTimeout(r, 10));
  ok('the page: what is given', list.map((e) => e.state[0]).join() === [HERE, HERE, HERE, NONE, NONE, NONE, NONE, NONE, NONE, LEFT, HERE].join(), list.map((e) => e.state[0]).join());
  ok('the page: the bytes given', list.every((e) => (e.state[0] === HERE ? Buffer.from(e.bytes).equals(file.subarray(e.from, e.from + e.bytes.length)) : e.bytes.every((v) => v === 0))));
  ok('the page: one request at a time, none for what is not wanted', most === 1 && asked.length === 10 && !asked.includes('good 3'), `${most} at once; ${asked.join(', ')}`);
  ok('the page: the bytes counted', bytes === 4 * M + 10 + 2000, bytes);
}

// the app's thread: `streams` files of 8 MiB in one archive read in turn, 64 KB each, `pause` ms between the reads of
// one (the clock is this test's); the page has each piece done at once
const thread = ({ streams, pause, hashes = null }) => {
  let clock = 0, blocked = 0, most = 0; const had = new Map(), asked = [], buffers = new Set(), real = performance.now, size = 400 * M; performance.now = () => clock;
  let out = 0; const a = aheadOfReads((list) => { for (const e of list) { asked.push(e.from / M); buffers.add(e.bytes.buffer); out++; most = Math.max(most, out); e.bytes[5] = e.from / M; Atomics.store(e.state, 0, HERE); } }, M);
  let good = true;
  for (let k = 0; k < 128; k++) {
    for (let s = 0; s < streams; s++) {
      const from = s * 19 * M + 100000 + k * 65536, end = from + 65536, began = clock;
      for (let i = Math.floor(from / M); i <= Math.floor((end - 1) / M); i++) {
        const key = `${i} pak`; if (had.has(key)) continue;
        const b = a.take(key); if (b) { out--; good &&= b[5] === i && b.length === M && !(b.buffer instanceof SharedArrayBuffer); } else blocked++;
        had.set(key, 1);
      }
      a.after('pak', () => '/files/pak', from, end, size, hashes, (key) => had.has(key), began);
    }
    clock += pause;
  }
  performance.now = real; return { blocked, asked, most, buffers: buffers.size, good, twice: asked.length - new Set(asked).size };
};
let r = thread({ streams: 1, pause: 1 }); ok('a file being loaded: nothing ahead', r.blocked === 9 && !r.asked.length, JSON.stringify(r));
r = thread({ streams: 1, pause: 40 }); ok('a file being played: one piece waited for', r.good && r.blocked === 1 && !r.twice && r.asked.length <= 8 + 4 && r.buffers <= 5, JSON.stringify(r));
const played = r.blocked;
r = thread({ streams: 4, pause: 40 }); ok('four played in turn', r.good && r.blocked === 4 && !r.twice && r.most <= 16 && r.buffers <= 16, JSON.stringify(r));
r = thread({ streams: 20, pause: 40 }); ok('twenty in turn: no more than without', r.good && r.blocked + r.asked.length <= 20 * 9 + 16 && !r.twice && r.most <= 16 && r.buffers <= 16, JSON.stringify(r));
r = thread({ streams: 1, pause: 40, hashes: Array(5).fill('0'.repeat(64)) }); ok('a piece without a hash: not asked for', r.asked.join() === '1,2,3,4', r.asked.join());
r = thread({ streams: 8, pause: 40 }); ok('eight played in turn', r.good && !r.twice && r.blocked + r.asked.length <= 8 * 9 + 16, JSON.stringify(r));
if (!failed) console.log(`ahead.js: a film of 9 pieces waits for ${played}; 8 films in turn: ${r.blocked} waited for, ${r.asked.length} ahead, ${r.buffers} buffers; what is wrong, short or of another file is not given`);
leave(failed);
