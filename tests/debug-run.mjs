// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-run.mjs: a debug run's files (web/gpu/debug-run.mjs, docs/debug-runs.md) and what tools/debug-run.mjs reads of them,
// with a clock, a back end and a window made up here. No GPU, no app.
import assert from 'node:assert/strict'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib';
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
    m.clock.t = 1500; m.run.drawn({ backend: m.backend, memory, gpu, load: () => structuredClone(spent), named });
    const more = (gpuMs, n) => { spent.thread.gpu += gpuMs / 2; spent.thread.encode += 1; spent.gpu.busy += gpuMs; spent.gpu.submissions += n; spent.gpu.by[1][1] += n; spent.gpu.by[1][2] += gpuMs; };
    for (let i = 1; i <= 3; i++) m.at(500 + i * 10); more(30, 6); m.at(540);     // (a sample ends with its fourth frame: 3 intervals, and the GPU 30 ms)
    for (let i = 5; i <= 7; i++) m.at(500 + i * 10); more(80, 8); m.at(580);     // (and another: 4 intervals, 80 ms)
    m.at(590); more(10, 2); spent.gpu.by[0][1] += 3; spent.gpu.by[0][2] += 5; spent.gpu.busy += 5; await m.run.end();   // (and what it did between passes)
    const r = readRun(m.folder), totals = r.samples.map((x) => x.total.load); assert.deepEqual(r.start.settings, { SW_GPU_LOAD: '2' });
    // (a sample is of the time since the one before, and the first of the time since the GPU was opened: not of the app's loading)
    assert.deepEqual(r.samples.map((x) => [x.from, x.to]), [[500, 540], [540, 580], [580, 590]]); assert.equal(r.gpu.at, 500);
    assert.deepEqual(totals[0], { thread: { gpu: 15, encode: 1, waited: 0 }, gpu: { busy: 30, submissions: 6 } }); assert.deepEqual(totals[1].gpu, { busy: 110, submissions: 14 }); assert.equal(totals[0].by, undefined);
    assert.deepEqual(totals.at(-1).by, [['render /Users/~/shader.vs', 16, 120], ['between passes', 3, 5]]); assert.equal(r.samples.at(-1).last, true);   // (what the GPU did before the app's first frame is not counted; a name is masked as a line is)
    const whole = loadOf(r); assert.deepEqual([whole.from, whole.to, whole.frames, whole.gpu.busy, whole.gpu.submissions, whole.thread.gpu, whole.thread.encode], [0.5, 0.59, 8, 125, 16, 60, 3]); assert(Math.abs(whole.seconds - 0.09) < 1e-9);
    // (of a part: the samples that hold it, whole; one that ends where the part begins or begins where it ends holds none of it)
    const part = loadOf(r, { from: 0.54, to: 0.58 }); assert.deepEqual([part.frames, part.gpu.busy, part.gpu.submissions, part.from, part.to], [4, 80, 8, 0.54, 0.58]);
    assert.equal(loadOf(r, { from: 99 }), null); assert.deepEqual([loadOf(r, { to: 0.54 }).frames, loadOf(r, { to: 0.54 }).gpu.busy], [3, 30]); assert.deepEqual([loadOf(r, { from: 0.58 }).frames, loadOf(r, { from: 0.58 }).gpu.busy], [1, 15]);
    assert.equal(saidOf(m.folder, { from: 99 }).find((l) => l.startsWith('  load')), '  load   none in the part asked for');
    const line = saidOf(m.folder).find((l) => l.startsWith('  load')); assert.match(line, /^ {2}load {3}0\.5 to 0\.6 s, 8 frames, ms a frame: the GPU 15\.63 \(139 % of the time\) in 2\.0 submissions; this thread [\d.]+; the add-on's: gpu 7\.50, encode 0\.38$/);
    assert.match(saidOf(m.folder).find((l) => l.includes('by pipeline')), /whole run: 96 % render \/Users\/~\/shader\.vs \(16 times\); 4 % between passes \(3 times\)$/);
    // a sample that was lost: the one after it is left out, since it would count the lost one's time as its own
    fs.rmSync(path.join(m.folder, 'samples/000002.json.gz')); const cut = loadOf(readRun(m.folder)); assert.deepEqual([cut.frames, cut.gpu.busy, cut.from, cut.to], [3, 30, 0.5, 0.54]);
    // without a meter the samples say nothing of it, and neither does the reader; a GPU without times says so
    const plain = make({ most: 4 }); plain.run.drawn({ backend: plain.backend, memory, gpu }); plain.at(1); await plain.run.end(); assert.equal(readRun(plain.folder).samples[0].total.load, undefined); assert.equal(loadOf(readRun(plain.folder)), null); assert(!saidOf(plain.folder).some((l) => l.includes('load')));
    const blind = make({ most: 4 }); blind.run.drawn({ backend: blind.backend, memory, gpu, load: () => ({ thread: { gpu: 1 }, gpu: null }), named: null }); blind.at(1); blind.at(2); await blind.run.end();
    assert.deepEqual(readRun(blind.folder).samples[0].total.load, { thread: { gpu: 0 }, gpu: null }); assert.match(saidOf(blind.folder).find((l) => l.startsWith('  load')), /the GPU says no times; /);
    // a meter that breaks is left, at the start or later, and the run goes on: never the app's frame, its timer or its end
    const broken = make({ most: 4 }); broken.run.drawn({ backend: broken.backend, memory, gpu, load: () => { throw new Error('gone'); } }); broken.at(1); await broken.run.end(); assert.equal(readRun(broken.folder).samples.length, 1); assert.deepEqual(broken.said, []);
    let calls = 0; const later = make({ most: 2 }); later.run.drawn({ backend: later.backend, memory, gpu, load: () => { if (calls++ > 1) throw new Error('the meter is gone'); return { thread: { gpu: calls }, gpu: null }; } });
    later.at(1); later.at(2); later.at(3); later.at(4); later.at(5); await later.run.end(); const kept = readRun(later.folder).samples;
    assert.deepEqual(kept.map((x) => x.total.load?.thread.gpu), [1, undefined, undefined]); assert.equal(kept.at(-1).last, true); assert.equal(framesOf(readRun(later.folder)).length, 4); assert.deepEqual(later.said, []);
    // by pipeline: only with the names (SW_GPU_LOAD=2), and only when the GPU has times inside a pass; 40 at most, and one without a name by its number
    const by = async (o) => { const x = make({ most: 4 }); x.run.drawn({ backend: x.backend, memory, gpu, ...o }); x.at(1); x.at(2); await x.run.end(); return readRun(x.folder).samples.at(-1).total.load; };
    const two = [[0, 1, 5], [5, 2, 7]], meter = (list, from = list.map(([k]) => [k, 0, 0])) => { let n = 0; return () => ({ thread: {}, gpu: { busy: 100 * n, submissions: n, by: n++ ? list : from } }); };
    assert.equal((await by({ load: meter(two) })).by, undefined); assert.equal((await by({ load: meter(two), named: null })).by, undefined); assert.equal((await by({ load: meter([[0, 600, 1000]]), named: new Map() })).by, undefined);
    assert.deepEqual((await by({ load: meter(two), named: new Map() })).by, [['pipeline 5', 2, 7], ['between passes', 1, 5]]);
    // (what is kept is to the hundredth of a ms)
    let q = 0; assert.deepEqual(await by({ load: () => ({ thread: { gpu: 1.006 * q }, gpu: { busy: 2.344 * q++, submissions: 0, by: [] } }) }), { thread: { gpu: 1.01 }, gpu: { busy: 2.34, submissions: 0 } });
    const many = Array.from({ length: 45 }, (_, i) => [i + 1, 1, 100 - i]), kept40 = (await by({ load: meter(many), named: new Map([[1, 'the first']]) })).by; assert.equal(kept40.length, 40); assert.deepEqual(kept40[0], ['the first', 1, 100]); assert.deepEqual(kept40.at(-1), ['pipeline 40', 1, 61]);
    // an app opens its GPU once: a second call begins nothing again (no second timer, the meter's first reading stays)
    const twice = make({ most: 2 }); let reads = 0; const first = { backend: twice.backend, memory, gpu, load: () => ({ thread: { gpu: 10 * ++reads }, gpu: null }) };
    twice.run.drawn(first); twice.run.drawn({ ...first, gpu: { ...gpu, name: 'another' } }); twice.at(1); twice.at(2); await twice.run.end(); const t = readRun(twice.folder);
    assert.equal(t.gpu.name, 'A GPU'); assert.deepEqual(t.samples.map((x) => x.total.load.thread.gpu), [10, 20]);
    // what the host says of itself in the first sample is of the time since the GPU was opened too: not of what the app did before
    const slow = make({ most: 2 }), until = Date.now() + 120; let x = 0; while (Date.now() < until) x += Math.sqrt(x + 1);
    slow.run.drawn({ backend: slow.backend, memory, gpu }); slow.at(1); slow.at(2); await slow.run.end(); const [one] = readRun(slow.folder).samples; assert(one.page < 60 && one.cpu < 100, `page ${one.page}, cpu ${one.cpu}`);
  }
  { // what the reader says of the load, of samples written here so that each figure is known: 60 frames a second from the 30th
    // second, the GPU busy 9.6 of every 10 s, this thread 5, 4, 6 and 5 s of the four samples; then 10 s without a frame
    const dir = () => { const d = path.join(top, `w${made++}`); fs.mkdirSync(path.join(d, 'samples'), { recursive: true }); fs.mkdirSync(path.join(d, 'files')); return d; };
    const put = (d, name, what) => fs.writeFileSync(path.join(d, name), name.endsWith('.gz') ? zlib.gzipSync(JSON.stringify(what)) : JSON.stringify(what));
    const samples = (pages, { by = null, last = true } = {}) => { let at = 30_010, k = 0; return pages.map((page, i) => {
      const frames = page === null ? [] : Array(i ? 600 : 599).fill(1666), from = at; at += frames.length * 16.66; if (page !== null) k++;
      const load = { thread: { gpu: 3000 * k, line: 2000 * k, waited: k }, gpu: { busy: 9600 * k + (page === null ? 750 : 0), submissions: 1200 * k } }, end = i === pages.length - 1;
      return { n: i + 1, from: (30 + 10 * i) * 1000, to: (40 + 10 * i) * 1000, frames: { from, each: frames }, page: page ?? 100, cpu: 1, memory: { process: 2 ** 30, app: 65536 }, long: [],
        total: { presents: 0, draws: 0, dispatches: 0, skipped: {}, errors: { count: 0, kinds: {} }, pipelines: { made: 0, waits: 0, waited: 0, longest: 0 }, load: { ...load, ...(end && by ? { by } : {}) } }, ...(end && last ? { last: true } : {}) }; }); };
    const run = (o = {}) => { const d = dir(); put(d, 'files/start.json', { format: 'pisco-debug-run', version: 1, began: '2026-12-31T00:00:00.000Z', tags: {}, app: { name: 'an app' }, args: [], settings: o.settings ?? {}, computer: { system: 'a system' } });
      put(d, 'files/gpu.json', { at: 30_000, ...gpu }); if (o.end) put(d, 'files/end.json', { ended: '2026-12-31T00:01:20.000Z', code: 0, signal: null, seconds: 80, marks: [], log: { lines: 0, left_out: 0 }, added: [], ...o.end });
      for (const x of samples(o.pages ?? [5000, 4000, 6000, 5000, null], o)) if (![o.lost].flat().includes(x.n)) put(d, `samples/${String(x.n).padStart(6, '0')}.json.gz`, x); return d; };
    const load = (d, range) => saidOf(d, range).filter((l) => l.startsWith('  load') || l.includes('by pipeline')).join('\n'), figures4 = 'ms a frame: the GPU 16.01 (96 % of the time) in 2.0 submissions; this thread 8.34; the add-on\'s: gpu 5.00, line 3.33';
    // the whole run: of the samples that hold its frames (not the last, in which the app drew nothing), by their own time
    const d = run(); assert.equal(load(d), `  load   30.0 to 70.0 s, 2399 frames, ${figures4}`);
    // a part: of the samples that hold its frames; --last counts back from the last frame, as the frames' line does
    assert.equal(load(d, { from: 43, to: 55 }), '  load   40.0 to 60.0 s, 1200 frames, ms a frame: the GPU 16.00 (96 % of the time) in 2.0 submissions; this thread 8.33; the add-on\'s: gpu 5.00, line 3.33');
    assert.equal(load(d, { last: 5 }), '  load   60.0 to 70.0 s, 600 frames, ms a frame: the GPU 16.00 (96 % of the time) in 2.0 submissions; this thread 8.33; the add-on\'s: gpu 5.00, line 3.33');
    assert.equal(load(d, { last: 5, to: 52 }), '  load   40.0 to 60.0 s, 1200 frames, ms a frame: the GPU 16.00 (96 % of the time) in 2.0 submissions; this thread 8.33; the add-on\'s: gpu 5.00, line 3.33');
    assert.equal(load(d, { from: 62, last: 100 }), '  load   60.0 to 70.0 s, 600 frames, ms a frame: the GPU 16.00 (96 % of the time) in 2.0 submissions; this thread 8.33; the add-on\'s: gpu 5.00, line 3.33');
    // a part in which the app drew nothing has no "a frame" to say it of
    assert.equal(load(d, { from: 72, to: 78 }), '  load   none in the part asked for'); assert.match(saidOf(d, { from: 72, to: 78 }).join('\n'), /frames none in the part asked for/);
    // the part the launcher was told (--to-mark report --last 12), which is what it prints at a run's end
    const own = run({ end: { marks: [{ name: 'report', at: 55_000 }], part: { toMark: 'report', last: 12 } } }); assert.equal(load(own), load(d, { from: 43, to: 55 })); assert.match(saidOf(own).join('\n'), /frames \(the 12 s before report\) /);
    // a sample that is lost: the one after it is left out, and the time is that of the samples counted, which the line says
    assert.equal(load(run({ lost: 2 })), '  load   30.0 to 70.0 s (20.0 s of it: a sample is lost), 1199 frames, ms a frame: the GPU 16.01 (96 % of the time) in 2.0 submissions; this thread 8.34; the add-on\'s: gpu 5.00, line 3.34');
    // (when the only sample that can be counted is one in which the app drew nothing, no load is said: there is no "a frame")
    const empty = saidOf(run({ pages: [5000, 4000, null, 5000, 6000], lost: [1, 4] })).join('\n'); assert.match(empty, /frames +\d+ in /); assert(!/load|NaN|Infinity/.test(empty), empty);
    // by pipeline: the first six; and when it was asked for and the run was ended from outside, that it is not there
    const eight = Array.from({ length: 8 }, (_, i) => [`p${i}`, 10, 8000 - 1000 * i]), lines = load(run({ by: eight, pages: [5000, 4000] })).split('\n');
    assert.equal(lines[1], '  the GPU\'s time by pipeline, whole run: 42 % p0 (10 times); 36 % p1 (10 times); 31 % p2 (10 times); 26 % p3 (10 times); 21 % p4 (10 times); 16 % p5 (10 times)');
    assert.equal(load(run({ settings: { SW_GPU_LOAD: '2' }, last: false })).split('\n')[1], '  the GPU\'s time by pipeline: not kept (it is in the sample a run ends with, and this run was ended from outside)');
    assert.equal(load(run({ settings: { SW_GPU_LOAD: '1' }, last: false })).split('\n').length, 1); assert.equal(load(run({ settings: { SW_GPU_LOAD: '2' } })).split('\n').length, 1);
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
