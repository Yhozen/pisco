// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-run.mjs: a debug run's files (web/gpu/debug-run.mjs, docs/debug-runs.md) and what tools/debug-run.mjs reads of them,
// with a clock, a back end and a window made up here. No GPU, no app.
import assert from 'node:assert/strict'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { masked, maskedIn, maskFor, openRun, tagsOf } from '../web/gpu/debug-run.mjs';
import { figures, framesOf, loadOf, readRun, said as saidOf, within } from '../tools/debug-run.mjs';

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-debug-run-')); let made = 0;
const memory = { buffer: { byteLength: 65536 } }, gpu = { name: 'A GPU', driver: '1', backend: 'metal', rays: true };
const back = () => ({ presents: 0, draws: 0, compute: { dispatches: 2 }, skipped: {}, errors: { count: 0, kinds: {} }, pipes: { made: 3, waits: 1, waited: 12.34, longest: 12.34 }, rays: { built: 4, updated: 1, triangles: 10, tops: 2, instances: 7, live: new Map([[1, {}]]) }, stops: () => [] });
const make = (o = {}) => {
  const folder = path.join(top, String(made++)), clock = { t: 1000 }, said = [], backend = back();
  const run = openRun({ folder, about: { app: { name: 'an app' }, args: ['/Users/somebody/a game', '--x'] }, say: (s) => said.push(s), now: () => clock.t, every: 3_600_000, ...o });
  return { folder, clock, said, backend, run, at: (t) => { clock.t = 1000 + t; run.frame(); } };
};
try {
  // the tags
  assert.deepEqual(tagsOf('benchmark=forest, rays=1'), { benchmark: 'forest', rays: '1' }); assert.deepEqual(tagsOf(''), {}); assert.deepEqual(tagsOf(undefined), {});
  assert.deepEqual(tagsOf('note=a b=c'), { note: 'a b=c' });
  for (const bad of ['forest', '=1', 'Rays=1', 'rays=', 'rays=1,', 'a=\n', `a=${'x'.repeat(65)}`]) assert.throws(() => tagsOf(bad), /SW_DEBUG_TAGS/, bad);
  // who the person is
  for (const [was, is] of [['/Users/somebody/a/b', '/Users/~/a/b'], ['C:\\Users\\somebody\\x', 'C:\\Users\\~\\x'], ['at /home/somebody: no', 'at /home/~: no'], ['A=/home/a\x1eB=/home/b/c', 'A=/home/~\x1eB=/home/~/c'], ['C:\\Game\\data', 'C:\\Game\\data']]) assert.equal(masked(was), is);
  { // and this computer's own names, wherever they are written as a word: its user, the user's folder, the computer (all made up here)
    const m = maskFor({ home: 'C:\\Users\\somebody else', user: 'sbody', host: 'Somebodys-Laptop.local' });
    for (const [was, is] of [['C:\\Users\\somebody else\\AppData', 'C:\\Users\\~\\AppData'], ['USER=sbody HOME=/Users/somebody else', 'USER=~ HOME=/Users/~'], ['/media/sbody/disk and /run/media/sbody/x', '/media/~/disk and /run/media/~/x'], ['sbody@somebodys-laptop', '~@~'],
      ['%2FUsers%2Fsbody%2Fx', '%2FUsers%2F~%2Fx'], ['Computer: SOMEBODYS-LAPTOP', 'Computer: ~'], ['C:\\Documents and Settings\\player\\x', 'C:\\Documents and Settings\\~\\x'], ['prosbody sbodys', 'prosbody sbodys'], ['HOME=/home/b PATH=/usr/bin', 'HOME=/home/~ PATH=/usr/bin']]) assert.equal(m(was), is);
    // a name that names nobody is left; one that is also a word is masked as the word too
    assert.equal(maskFor({ home: '/root', user: 'root', host: 'localhost' })('root at /root on localhost'), 'root at /root on localhost'); assert.equal(maskFor({ user: 'max' })('the maximum is max'), 'the maximum is ~'); assert.equal(maskFor({})('/Users/somebody/x'), '/Users/~/x');
  }

  { // only the fields that hold what a computer or an app wrote are masked, and their values alone: a file's own words stay
    assert.deepEqual(maskedIn({ format: '/Users/somebody/x', args: ['/Users/somebody/x', { '/home/a': '/home/a' }], none: undefined }, ['args', 'none', 'absent']), { format: '/Users/somebody/x', args: ['/Users/~/x', { '/home/a': '/home/~' }], none: undefined });
    const m = make({ env: { SW_DEBUG_TAGS: 'where=/Users/somebody', SW_ENVIRON: 'HOME=/home/somebody' } }); await m.run.end(); const r = readRun(m.folder);
    assert.deepEqual(r.start.tags, { where: '/Users/somebody' }); assert.deepEqual(r.start.settings, { SW_ENVIRON: 'HOME=/home/~' }); assert.equal(r.start.format, 'pisco-debug-run');
  }
  { // a run: what was started, then what draws it, then its samples, the last at its end
    const m = make({ env: { SW_DEBUG_TAGS: 'rays=1', SW_GPU_RAYS: '0', SW_ENVIRON: 'HOME=/home/somebody', SW_SAVES: '/Users/somebody/saves' } }), times = [[], [5, 15.004, 25.008]], window = { times: () => times.shift() ?? [], shown: 3, sound: () => ({ given: 100, silent: 1 }) };
    m.clock.t = 1100; m.run.drawn({ backend: m.backend, memory, window, gpu });
    m.at(200); m.at(203.333); m.at(206.666); m.at(209.999); m.backend.presents = 4; m.backend.stops = () => [{ n: 1, from: 1200, to: 1260, ms: 60, waits: { app: 59.96, page: 0.04 }, own: {}, counts: {}, meanwhile: {}, files: [] }];
    await m.run.end();
    const text = fs.readFileSync(path.join(m.folder, 'files/start.json'), 'utf8'), r = readRun(m.folder), [s] = r.samples;
    assert(!text.includes('somebody')); assert(!text.includes('SW_SAVES')); assert.deepEqual(r.start.settings, { SW_GPU_RAYS: '0', SW_ENVIRON: 'HOME=/home/~' }); assert.deepEqual(r.start.tags, { rays: '1' }); assert.deepEqual(r.start.args, ['/Users/~/a game', '--x']);
    assert.deepEqual(r.gpu, { at: 100, ...gpu }); assert.equal(r.samples.length, 1); assert.equal(s.last, true); assert.equal(s.to, 210);
    assert.deepEqual(s.frames, { from: 200, each: [333, 334, 333] });   // (their sum is right to a hundredth: 9.999 ms is 10.00)
    assert.deepEqual(s.shown, { from: 105, each: [1000, 1001] });       // (from the window's own clock to the run's)
    assert.deepEqual(s.long, [{ frame: 1, at: 260, ms: 60, waits: { app: 60 }, own: {}, counts: {}, meanwhile: {} }]);
    assert.deepEqual(s.total, { presents: 4, draws: 0, dispatches: 2, skipped: {}, errors: { count: 0, kinds: {} }, pipelines: { made: 3, waits: 1, waited: 12.3, longest: 12.3 }, rays: { built: 4, updated: 1, triangles: 10, tops: 2, instances: 7 }, shown: 3, sound: { given: 100, silent: 1 } });
    assert.deepEqual(fs.readdirSync(m.folder, { recursive: true }).sort(), ['files', path.join('files', 'gpu.json'), path.join('files', 'start.json'), 'samples', path.join('samples', '000001.json.gz')]); assert.deepEqual(m.said, []);
    assert.throws(() => openRun({ folder: m.folder, about: {}, say() {} }), /has a run in it/);
  }
  { // what the native host says of itself in each sample: the time its thread was busy and its processor time since the sample
    // before, in ms, and the process's memory. Of the computer, its system and never its name; every setting of its list
    const all = ['SW_GPU_BACKEND', 'SW_GPU_NAME', 'SW_GPU_RAYS', 'SW_GPU_HITCHES', 'SW_GPU_LOAD', 'SW_WINDOW', 'SW_DISPLAY', 'SW_CLOCK', 'SW_PACE', 'SW_ENVIRON'];
    const m = make({ most: 2, env: Object.fromEntries([...all, 'SW_SAVES', 'PATH'].map((k) => [k, 'v'])) }); m.run.drawn({ backend: m.backend, memory, gpu });
    const busy = Date.now() + 80; let x = 0; while (Date.now() < busy) x += Math.sqrt(x + 1);
    m.at(1); m.at(2); await new Promise((go) => setTimeout(go, 40)); m.at(3); m.at(4); await m.run.end();
    const r = readRun(m.folder), [one, two] = r.samples;
    assert(one.page >= 60 && one.page < 5000, `page ${one.page}`); assert(one.cpu >= 20 && one.cpu < 5000, `cpu ${one.cpu}`); assert(two.page < one.page / 2, `page ${two.page} after ${one.page}`); assert(two.cpu < one.cpu, `cpu ${two.cpu} after ${one.cpu}`);
    assert(one.memory.process > 16 << 20 && one.memory.process < 2 ** 36, `memory ${one.memory.process}`); assert.equal(one.memory.app, 65536); assert.equal(one.memory.heap, undefined);
    assert.deepEqual(Object.keys(r.start.settings).sort(), [...all].sort()); assert.equal(r.start.computer.system, process.platform); assert.equal(typeof r.start.computer.load, 'number'); assert.equal(r.start.page, undefined);
    // (the reader says the process's memory, in GiB)
    const words = saidOf(m.folder).join('\n'); assert(words.includes(`, ${(r.samples.at(-1).memory.process / 2 ** 30).toFixed(1)} GiB`), words); assert(!words.includes("the app's memory")); assert(!words.includes('in a page'));
  }
  { // more frames than a sample holds: it ends early, and no frame is lost or counted twice between two
    const m = make({ most: 4 }); m.run.drawn({ backend: m.backend, memory, gpu }); let t = 0; const want = [];
    for (let i = 0; i < 10; i++) { const d = 1.111 + i; t += d; m.at(t); if (i) want.push(d); }
    m.backend.stops = () => [0, 1].map((n) => ({ n, to: 1500, ms: 50, waits: {}, own: {}, counts: {}, meanwhile: {} })); await m.run.end();
    const r = readRun(m.folder), f = framesOf(r); assert.deepEqual(r.samples.map((s) => [s.n, s.frames.each.length]), [[1, 3], [2, 4], [3, 2]]);
    assert.equal(f.length, 9); f.forEach((x, i) => assert(Math.abs(x.ms - want[i]) <= 0.011)); assert(Math.abs(f.at(-1).at - t) < 0.011); assert.equal(r.samples[0].shown, undefined);
    assert.deepEqual(r.samples.map((s) => s.long.length), [0, 0, 2]);
  }
  { // a long frame is in one sample only, though the back end keeps it; the timer's samples
    const m = make({ every: 5 }); m.run.drawn({ backend: m.backend, memory, gpu }); m.at(1); m.backend.stops = () => [{ n: 7, to: 1100, ms: 70, waits: {}, own: {}, counts: {}, meanwhile: {} }];
    const until = Date.now() + 5000; while (Date.now() < until && !fs.existsSync(path.join(m.folder, 'samples/000003.json.gz'))) await new Promise((go) => setTimeout(go, 5));
    const cut = readRun(m.folder); assert(cut.samples.length >= 3); assert(!cut.samples.at(-1).last); await m.run.end();   // (a run cut short has no last sample)
    const r = readRun(m.folder); assert.equal(r.samples.at(-1).last, true); assert.deepEqual(r.samples.flatMap((s) => s.long.map((l) => l.frame)), [7]); assert.equal(framesOf(r).length, 0);
  }
  { // a disk that takes no more: said once, and the app goes on
    const m = make({ most: 2 }); await new Promise((go) => setTimeout(go, 20));   // (several samples are on their way to it)
    m.run.drawn({ backend: m.backend, memory, gpu }); fs.rmSync(path.join(m.folder, 'samples'), { recursive: true }); fs.writeFileSync(path.join(m.folder, 'samples'), '');
    for (let i = 0; i < 9; i++) m.at(i); await m.run.end(); m.at(5); await m.run.end(); assert.equal(m.said.length, 1); assert.match(m.said[0], /^debug run: .*nothing more is recorded$/);
  }
  { // level "gpu": how busy the GPU and the host's threads were, counted from the moment the app opened its GPU; by pipeline at the end
    const m = make({ most: 4, env: { SW_GPU_LOAD: '2', SW_OTHER: 'x' } }), spent = { thread: { gpu: 100, encode: 50, waited: 7 }, gpu: { busy: 1000, submissions: 10, by: [[0, 10, 400], [7, 10, 600], [9, 1, 0]] } };
    const named = new Map([[7, 'render /Users/somebody/shader.vs'], [9, 'never used']]);
    m.run.drawn({ backend: m.backend, memory, gpu, load: () => structuredClone(spent), named });
    const more = (gpuMs, n) => { spent.thread.gpu += gpuMs / 2; spent.thread.encode += 1; spent.gpu.busy += gpuMs; spent.gpu.submissions += n; spent.gpu.by[1][1] += n; spent.gpu.by[1][2] += gpuMs; };
    for (let i = 1; i <= 3; i++) m.at(i * 10); more(30, 6); m.at(40);     // (a sample ends with its fourth frame: 3 intervals, and the GPU 30 ms)
    for (let i = 5; i <= 7; i++) m.at(i * 10); more(80, 8); m.at(80);     // (and another: 4 intervals, 80 ms)
    m.at(90); more(10, 2); spent.gpu.by[0][1] += 3; spent.gpu.by[0][2] += 5; await m.run.end();   // (and what it did between passes)
    const r = readRun(m.folder), totals = r.samples.map((s) => s.total.load); assert.deepEqual(r.start.settings, { SW_GPU_LOAD: '2' });
    assert.deepEqual(totals[0], { thread: { gpu: 15, encode: 1, waited: 0 }, gpu: { busy: 30, submissions: 6 } }); assert.deepEqual(totals[1].gpu, { busy: 110, submissions: 14 }); assert.equal(totals[0].by, undefined);
    assert.deepEqual(totals.at(-1).by, [['render /Users/~/shader.vs', 16, 120], ['between passes', 3, 5]]); assert.equal(r.samples.at(-1).last, true);   // (what the GPU did before the app's first frame is not counted; a name is masked as a line is)
    const whole = loadOf(r); assert.deepEqual([whole.frames, whole.gpu.busy, whole.gpu.submissions, whole.thread.gpu, whole.thread.encode], [8, 120, 16, 60, 3]);
    const part = loadOf(r, { from: r.samples[1].from / 1000 + 0.0001, to: r.samples[1].to / 1000 }); assert.deepEqual([part.frames, part.gpu.busy, part.gpu.submissions], [4, 80, 8]);   // (of a part: the samples that hold it, whole)
    assert.equal(loadOf(r, { from: 99 }), null); assert.deepEqual([loadOf(r, { last: 0.005 }).frames, loadOf(r, { last: 0.005 }).gpu.busy], [1, 10]); assert.deepEqual([loadOf(r, { to: 0.04 }).frames, loadOf(r, { to: 0.04 }).gpu.busy], [3, 30]);
    assert.equal(saidOf(m.folder, { from: 99 }).find((l) => l.startsWith('  load')), '  load   none in the part asked for');
    const line = saidOf(m.folder).find((l) => l.startsWith('  load')); assert.match(line, /^ {2}load {3}0\.0 to 0\.1 s, 8 frames, ms a frame: the GPU 15\.00 \(133 % of the time\) in 2\.0 submissions; this thread [\d.]+; the add-on's: gpu 7\.50, encode 0\.38$/);
    assert.match(saidOf(m.folder).find((l) => l.includes('by pipeline')), /whole run: 100 % render \/Users\/~\/shader\.vs \(16 times\); 4 % between passes \(3 times\)$/);
    // a sample that was lost: the one after it is left out, since it would count the lost one's time as its own
    fs.rmSync(path.join(m.folder, 'samples/000002.json.gz')); const cut = loadOf(readRun(m.folder)); assert.deepEqual([cut.frames, cut.gpu.busy], [3, 30]);
    // without a meter the samples say nothing of it, and neither does the reader; a GPU without times says so
    const plain = make({ most: 4 }); plain.run.drawn({ backend: plain.backend, memory, gpu }); plain.at(1); await plain.run.end(); assert.equal(readRun(plain.folder).samples[0].total.load, undefined); assert.equal(loadOf(readRun(plain.folder)), null); assert(!saidOf(plain.folder).some((l) => l.includes('load')));
    const blind = make({ most: 4 }); blind.run.drawn({ backend: blind.backend, memory, gpu, load: () => ({ thread: { gpu: 1 }, gpu: null }), named: null }); blind.at(1); blind.at(2); await blind.run.end();
    assert.deepEqual(readRun(blind.folder).samples[0].total.load, { thread: { gpu: 0 }, gpu: null }); assert.match(saidOf(blind.folder).find((l) => l.startsWith('  load')), /the GPU says no times; /);
    // (a meter that breaks is left, and the run goes on)
    const broken = make({ most: 4 }); broken.run.drawn({ backend: broken.backend, memory, gpu, load: () => { throw new Error('gone'); } }); broken.at(1); await broken.run.end(); assert.equal(readRun(broken.folder).samples.length, 1); assert.deepEqual(broken.said, []);
  }
  { // an app that never opened its GPU
    const m = make(); await m.run.end(); const r = readRun(m.folder); assert.equal(r.gpu, null); assert.deepEqual(r.samples, []);
  }
  // the figures: 99 frames of 10 ms and one of 110
  const f = Array.from({ length: 100 }, (_, i) => ({ ms: i === 50 ? 110 : 10, at: 0 })); let at = 0; for (const x of f) x.at = at += x.ms;
  const g = figures(f); assert.deepEqual([g.frames, g.seconds, g.p50, g.p99, g.longest], [100, 1.1, 10, 110, 110]); assert(Math.abs(g.fps - 90.909) < 0.001); assert(Math.abs(g.low - 9.0909) < 0.001);
  assert.equal(within(f, { last: 0.1 }).length, 10); assert.equal(within(f, { from: 0.1, to: 0.2 }).length, 10); assert.equal(figures([]), null);
} finally { fs.rmSync(top, { recursive: true, force: true }); }
console.log('a debug run: its tags, nobody\'s name in it, each frame once and its time right, a sample that ends early, a run cut short, a full disk, and what is read of it');
