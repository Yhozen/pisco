// SPDX-License-Identifier: GPL-2.0-or-later
// tests/audio/ring.mjs: the page's sound card and the computer have two clocks. web/browser/audio-worklet.js as the
// page loads it, against a mixer in JavaScript that does what rt/mixer.c's thread does (its numbers are read from
// that file), on a made-up time: no sound, no browser, no waiting. Every frame the mixer writes is its own number,
// so a frame lost, repeated or replaced by silence is seen in what the worklet gives out.
// `node tests/audio/ring.mjs native`: the native host's reader (crates/native-gpu/src/sound.rs) in the worklet's place.
import fs from 'node:fs';
import vm from 'node:vm';
import { createRequire } from 'node:module';
import { leave } from '../../web/leave.mjs';

const root = new URL('../../', import.meta.url), text = (f) => fs.readFileSync(new URL(f, root), 'utf8');
const c = text('rt/mixer.c'), number = (n) => +c.match(new RegExp(`#define ${n} (\\d+)`))[1];
const RATE = 48000, RING = number('RING_FRAMES'), LEAD = number('LEAD'), LATE = number('LATE'), BLOCK = number('BLOCK'), PASS = +c.match(/timespec ts = \{0, (\d+)\}/)[1] / 1e9;
let failed = 0;
const check = (ok, what) => { console.log(`${ok ? 'ok  ' : 'FAIL'}  ${what}`); if (!ok) failed = 1; };
check(/s64 target = .*\/ 1e6 \* MIXER_RATE\) \+ lead \+ \(s32\)__atomic_load_n\(&ring\[8\], \w+\) - skipped;/.test(c) && c.includes('if (target - mixed > LATE) { skipped += target - mixed - lead; target = mixed + lead; }')
  && /static void mixer_main\([^]*?for \(;;\) \{ mix_ahead\(c, LEAD\);/.test(c),
  'rt/mixer.c mixes up to its clock, LEAD and header word 8, and leaves out a stop longer than a second, as the mixer here');

const native = process.argv[2] === 'native' ? createRequire(import.meta.url)((await import('../../web/gpu/native.mjs')).addonPath()) : null;
// (the add-on gives left and right by turns: as the worklet, a channel after the other)
function reader() {
  const both = new Float32Array(256), r = { port: {}, read: -1, process(_, [[left, right]]) { r.read = native.soundPull(both); for (let i = 0; i < 128; i++) { left[i] = both[2 * i]; right[i] = both[2 * i + 1]; } } };
  r.port.onmessage = ({ data }) => native.soundTry(new Uint8Array(data.buffer)); return r;
}
function worklet() {
  if (native) return reader();
  let Ring;
  vm.runInNewContext(text('web/browser/audio-worklet.js'), { AudioWorkletProcessor: class { constructor() { this.port = {}; } }, registerProcessor: (name, k) => { Ring = k; }, Uint32Array, Float32Array, Atomics, Math });
  return new Ring();
}
// `seconds` with a card `ppm` millionths fast that takes `batch` frames at once. obeys: the mixer reads word 8.
// late: [[at, for]]: the mixer's thread does not run; held: its clock stands; away: the card asks for nothing (seconds)
function run({ ppm = 0, seconds, batch = 512, obeys = true, late = [], held = [], again = 0, away = [], virtual = 0 }) {
  const buffer = new SharedArrayBuffer(64 + RING * 8), u32 = new Uint32Array(buffer, 0, 16), i32 = new Int32Array(buffer, 0, 16), data = new Float32Array(buffer, 64);
  u32[2] = RING; u32[3] = RATE; u32[4] = 2; u32[5] = virtual;
  let node = worklet(); node.port.onmessage({ data: { buffer, addr: 0 } });
  let seed = 1; const random = () => (seed = (seed * 48271) % 2147483647) / 2147483647;
  const inside = (list, t) => list.find(([at, n]) => t >= at && t < at + n), stood = (t) => held.reduce((s, [at, n]) => s + Math.max(0, Math.min(n, t - at)), 0);
  const out = [[new Float32Array(128), new Float32Array(128)]], r = { silence: 0, gaps: [], lost: 0, repeated: 0, jumps: [], lo: Infinity, hi: 0, rows: [] };
  let w = 0, skipped = 0, mix = 0, card = 0.02, next = -1, row = null;
  while (card < seconds) {
    if (mix <= card) {   // the mixer's thread wakes
      const l = inside(late, mix); if (l) { mix = l[0] + l[1]; continue; }
      let target = Math.floor((mix - stood(mix)) * RATE) + LEAD + (obeys ? Atomics.load(i32, 8) : 0) - skipped;
      if (target - w > LATE) { skipped += target - w - LEAD; target = w + LEAD; }
      r.most = Math.max(r.most ?? 0, target - w);
      while (w < target) { const n = Math.min(BLOCK, target - w); for (let i = 0; i < n; i++, w++) { const at = w % RING; data[2 * at] = (w & 0xffff) + 1; data[2 * at + 1] = w >>> 16; } u32[0] = w; }
      mix += PASS + random() * 0.002; continue;
    }
    if (inside(away, card)) { card += batch / RATE; continue; }
    if (again && card >= again) { again = 0; next = -1; node = worklet(); node.port.onmessage({ data: { buffer, addr: 0 } }); }   // (`next`: a new one may begin anywhere)
    for (let k = 0; k < batch; k += 128) {
      const level = w - Math.max(0, node.read); node.process([], out);
      if (next >= 0) { r.lo = Math.min(r.lo, level); r.hi = Math.max(r.hi, level); if (!row || card >= row.t + 1) r.rows.push(row = { t: card, sum: 0, n: 0 }); row.sum += level; row.n++; }
      for (let i = 0; i < 128; i++) {
        const low = out[0][0][i]; if (!low) { if (next >= 0) { r.silence++; if (!r.gaps.length || card > r.gaps.at(-1) + 0.2) r.gaps.push(card); } continue; }
        const at = low - 1 + out[0][1][i] * 65536;
        if (next >= 0 && at !== next) { if (at > next) r.lost += at - next; else r.repeated += next - at; r.jumps.push(card); }
        next = at + 1;
      }
    }
    card += batch / RATE / (1 + ppm / 1e6);
  }
  r.more = Atomics.load(i32, 8); r.read = u32[1]; r.next = next; r.mean = (a, b) => { const x = r.rows.filter((q) => q.t >= a && q.t < b); return x.reduce((s, q) => s + q.sum, 0) / x.reduce((s, q) => s + q.n, 0); };
  return r;
}
const ms = (f) => `${(f / 48).toFixed(1)} ms`, whole = (r) => !r.silence && !r.lost && !r.repeated;

// 20 minutes with the card 200 millionths fast and slow, taking a few frames or many at once
for (const batch of [128, 512, 2048]) for (const ppm of [200, -200]) {
  const r = run({ ppm, seconds: 1200, batch }), m = r.rows.slice(60).map((q) => q.sum / q.n), lo = Math.min(...m), hi = Math.max(...m);
  check(whole(r) && lo > LEAD - 240 && hi < LEAD + 240 && r.read === r.next, `the card ${Math.abs(ppm)} millionths ${ppm > 0 ? 'fast' : 'slow'}, ${batch} frames at once, 20 minutes: none lost, repeated or silent; the ring holds ${ms(lo)} to ${ms(hi)} (a second's mean; at one moment ${ms(r.lo)} to ${ms(r.hi)}); ${r.more} frames mixed beyond the clock`);
}
// the same with a mixer that does not read the word: what this is for (and that the counting here sees it)
{ const f = run({ ppm: 200, seconds: 1200, obeys: false }), s = run({ ppm: -200, seconds: 1200, obeys: false });
  check(f.silence > 0 && !f.lost && s.lost > 0 && !s.silence, `without it: the fast card finds the ring empty from ${f.gaps[0]?.toFixed(0)} s on (${f.gaps.length} times, ${ms(f.silence)} of silence); the slow one leaves out ${ms(s.lost)} at ${s.jumps.map((t) => t.toFixed(0)).join(', ')} s`); }
{ const r = run({ seconds: 300 }); check(whole(r) && Math.abs(r.more) <= 480, `equal clocks: ${r.more} frames beyond the clock after 5 minutes`); }
// the mixer's thread is 80 ms late, twice: heard once, as before
{ const o = { seconds: 300, late: [[60, 0.08], [240, 0.08]] }, r = run(o), before = run({ ...o, obeys: false });
  check(r.gaps.length === 1 && before.gaps.length === 1 && !r.lost && !r.repeated, `a mixer 80 ms late at 60 s and at 240 s: ${ms(r.silence)} of silence the first time, none the second; the ring holds ${ms(r.mean(200, 240))} by then`); }
// the clock held for 300 ms ([quirks] longest_frame): the ring runs empty; the lead comes back
{ const o = { seconds: 180, held: [[60, 0.3]] }, r = run(o), before = run({ ...o, obeys: false });
  check(!r.lost && !r.repeated && r.gaps.at(-1) < 62 && r.mean(150, 180) > LEAD - 240, `the mixer's clock held for 300 ms: the ring holds ${ms(r.mean(62, 63))} two seconds later, ${ms(r.mean(150, 180))} after 90 seconds, and no silence after ${r.gaps.at(-1).toFixed(1)} s (without it ${ms(before.mean(150, 180))}, and silence ${before.gaps.length} times)`); }
// the browser stops the sound for 5 s, then the whole page for 30 s: it goes on with what is new, as before
{ const r = run({ seconds: 120, away: [[60, 5]] }); check(!r.silence && r.jumps.length === 1 && Math.abs(r.more) <= 480, `the card asks for nothing for 5 s: one step over ${(r.lost / RATE).toFixed(2)} s, no silence, ${r.more} frames beyond the clock at the end`); }
{ const r = run({ seconds: 180, away: [[60, 30]], late: [[60, 30.02]] }), m = r.mean(150, 180); check(r.gaps.every((t) => t < 91) && Math.abs(m - LEAD) < 240, `card and mixer stopped for 30 s, the mixer back 20 ms after the card: ${ms(r.silence)} of silence, then the ring holds ${ms(m)}`); }
// the whole page stopped for 10 minutes (Back, then Forward): the mixer does not make up for them
{ const r = run({ seconds: 900, away: [[60, 600]], late: [[60, 600.02]] }), m = r.mean(800, 900);
  check(!r.lost && !r.repeated && r.most <= LATE && r.gaps.every((t) => t < 661) && Math.abs(m - LEAD) < 240, `card and mixer stopped for 10 minutes: ${r.most} frames mixed at once at most, none lost, ${ms(r.silence)} of silence, then the ring holds ${ms(m)}`); }
// a new worklet on the same ring after 10 minutes (the page came back: main.js opens a new context), with a fast card
{ const r = run({ seconds: 900, ppm: 200, again: 600 }), m = r.rows.filter((q) => q.t > 605).map((q) => q.sum / q.n);
  check(whole(r) && Math.min(...m) > LEAD - 240 && Math.max(...m) < LEAD + 240, `a new worklet on the same ring: none lost, repeated or silent after it; the ring holds ${ms(Math.min(...m))} to ${ms(Math.max(...m))}`); }
{ const r = run({ seconds: 60, ppm: 200, virtual: 1 }); check(r.more === 0, 'a virtual clock: nothing is asked of the mixer'); }
leave(failed);
