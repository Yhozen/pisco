// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-page.mjs: the debug run of a game in a page (web/debug/page.js, docs/debug-runs.md): what it makes and in which
// order, what it does with a place's answers, and the run as tools/serve.mjs --runs keeps it and tools/debug-run.mjs reads it.
// With a clock, a back end and a browser made up here: no Chrome, no GPU, no app.
import assert from 'node:assert/strict'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib';
import { spawn } from 'node:child_process'; import { fileURLToPath } from 'node:url';
import { LONG, openPageRun } from '../web/debug/page.js'; import { RUN } from '../web/debug/names.js';
import { readRun, said } from '../tools/debug-run.mjs';

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-debug-page-')), root = fileURLToPath(new URL('..', import.meta.url));
const memory = { buffer: { byteLength: 65536 } }, gpu = { name: 'a gpu', vendor: 'a maker', architecture: null, backend: 'webgpu', rays: false };
const back = () => ({ presents: 0, draws: 0, skipped: {}, errors: { count: 0, kinds: {} }, pipes: { made: 3, waits: 1, waited: 12.34, longest: 12.34 }, stops: () => [] });
const nav = { userAgent: 'a browser', platform: 'a system', hardwareConcurrency: 8, deviceMemory: 4 }, about = { app: { name: 'an app' }, args: ['/Users/somebody/a game', '--x'] };
const text = (f) => (f.name.endsWith('.gz') ? zlib.gunzipSync(f.bytes) : Buffer.from(f.bytes)).toString(), json = (f) => JSON.parse(text(f));
// a page's run whose place is made up: `answers` are what the place says, in turn (kept when there are none left)
const make = ({ query = 'SW_DEBUG_RUN=1', answers = [], ...o } = {}) => {
  const clock = { t: 1000 }, lines = [], got = [], asked = [], slept = [];
  const send = async (place, at, bytes, options = {}) => { asked.push({ ...at, place, options }); const a = answers.shift() ?? { kept: true, there: false }; if (a.kept) got.push({ ...at, bytes }); return a; };
  const run = openPageRun({ q: new URLSearchParams(query), origin: 'http://a.place', about, say: (s) => lines.push(s), send, now: () => clock.t, nav, screen: { width: 800, height: 600 }, sleep: async (ms) => { slept.push(ms); }, every: 3_600_000, ...o });
  return { run, clock, lines, got, asked, slept, backend: back(), at(t) { clock.t = 1000 + t; run.frame(); }, names: () => got.map((f) => `${f.kind}/${f.name}`) };
};
const until = async (what, ms = 5000) => { const end = Date.now() + ms; while (Date.now() < end) { if (await what()) return; await new Promise((go) => setTimeout(go, 5)); } assert.fail('it did not come'); };

try {
  assert.equal(LONG, 50);
  { // a run: what was started, the power, what draws it, its samples, what was printed, its end: each file once, in the order made
    const m = make({ query: 'SW_DEBUG_RUN=1&SW_DEBUG_TAGS=test=one,host=page&power=battery&scale=2&SW_CLOCK=16667&SW_SAVES=x&mark=loaded=^level \\d&mark=never=xyz' });
    assert.match(m.run.run, RUN); assert.equal(m.run.long, 50); assert.deepEqual(m.lines, [`debug run ${m.run.run}: its files go to http://a.place`]);
    m.clock.t = 1100; m.run.drawn({ backend: m.backend, memory, gpu });
    m.run.printed(1, 'starting\nlevel 1 of /Users/somebody/x\r\nhalf a '); m.clock.t = 1150; m.run.printed(1, 'line\n'); m.run.printed(2, 'the page says\n');
    m.at(200); m.at(203.333); m.at(206.666); m.at(209.999); m.backend.presents = 4; m.clock.t = 1300; m.run.printed(1, 'no line break at the end');
    await m.run.end({ code: 0 });
    // (the power comes when the browser says it: here, at the end)
    assert.deepEqual(m.names(), ['files/start.json', 'files/gpu.json', 'samples/000001.json.gz', 'files/log-000001.txt.gz', 'files/machine.json', 'files/end.json']);
    assert(m.asked.every((a) => a.run === m.run.run && a.place.url === 'http://a.place' && a.place.key === null));
    const [start, drawn, sample, log, machine, end] = m.got;
    assert.deepEqual({ ...json(start), began: null }, { format: 'pisco-debug-run', version: 1, began: null, tags: { test: 'one', host: 'page' }, app: { name: 'an app' }, args: ['/Users/~/a game', '--x'], page: true,
      settings: { SW_CLOCK: '16667', scale: '2' }, computer: { system: 'a system', agent: 'a browser', threads: 8, memory: 4 * 2 ** 30, screen: [800, 600], ratio: null } });
    assert.deepEqual(json(machine), { power: { source: 'battery', percent: null } }); assert.deepEqual(json(drawn), { at: 100, ...gpu });
    const s = json(sample); assert.deepEqual(s.frames, { from: 200, each: [333, 334, 333] }); assert.equal(s.last, true); assert.deepEqual(s.memory, { process: null, heap: null, app: 65536 }); assert.equal(s.total.presents, 4); assert.equal(s.page, undefined);
    assert.equal(text(log), '100\t1\tstarting\n100\t1\tlevel 1 of /Users/~/x\n150\t1\thalf a line\n150\t2\tthe page says\n300\t1\tno line break at the end\n');
    const e = json(end); assert.deepEqual({ ...e, ended: null }, { ended: null, code: 0, signal: null, seconds: 0.3, marks: [{ name: 'loaded', at: 100 }], log: { lines: 5, left_out: 0 }, added: [], power: { source: 'battery', percent: null } });
    assert.equal(m.lines.at(-1), `debug run ${m.run.run}: all of it is sent`); assert.equal(m.lines.length, 2);
    // after its end nothing more is made
    m.run.printed(1, 'late\n'); m.run.frame(); m.run.leave(); await m.run.end({ code: 1 }); await m.run.settled(); assert.equal(m.got.length, 6);
  }
  { // the run's name, when the address gives one; an app that failed: its last lines, and why
    const m = make({ query: 'SW_DEBUG_RUN=20261231-010203-abcdef', nav: { getBattery: async () => ({ charging: true, level: 0.805 }) } });
    assert.equal(m.run.run, '20261231-010203-abcdef'); m.run.printed(1, `one\n${'x'.repeat(2100)}\n`); await m.run.end({ code: 3, failed: 'a trap at /home/somebody/x' });
    const e = json(m.got.at(-1)); assert.equal(e.code, 3); assert.equal(e.failed, 'a trap at /home/~/x'); assert.deepEqual(e.last, ['one', `${'x'.repeat(2000)} (100 more)`]); assert.deepEqual(e.power, { source: 'ac', percent: 81 });
    assert.deepEqual(json(m.got.at(-2)), { power: { source: 'ac', percent: 81 } }); assert.deepEqual(json(m.got[0]).computer, { system: null, agent: null, threads: null, memory: null, screen: [800, 600], ratio: null });
    // (an app that never opened its GPU has no sample, and no gpu.json)
    assert.deepEqual(m.names(), ['files/start.json', 'files/log-000001.txt.gz', 'files/machine.json', 'files/end.json']);
  }
  { // a browser that does not say its power, and one whose answer fails: the run says nothing of it
    for (const n of [{}, { getBattery: async () => { throw new Error('no'); } }]) { const m = make({ nav: n }); await m.run.end({ code: 0 }); assert.deepEqual(m.names(), ['files/start.json', 'files/machine.json', 'files/end.json']); assert.deepEqual(json(m.got[1]), { power: null }); }
  }
  { // tags and marks that are none: the run does not begin
    for (const [query, why] of [['SW_DEBUG_RUN=1&SW_DEBUG_TAGS=Rays', /SW_DEBUG_TAGS/], ['SW_DEBUG_RUN=1&mark=loaded', /mark=loaded: <name>=<pattern>/], ['SW_DEBUG_RUN=1&mark=a=(', /mark=a=\(: /], ['SW_DEBUG_RUN=1&mark=A=x', /<name>=<pattern>/]]) assert.throws(() => make({ query }), why, query);
  }
  { // a place that puts a file off is asked again for the same file, after what it said, and the order holds
    const m = make({ answers: [{ later: true, wait: 7 }, { later: true, wait: null }, { later: true, wait: null }, { later: true, wait: 600 }] });
    await m.run.end({ code: 0 }); assert.deepEqual(m.slept, [7000, 1000, 2000, 60_000]);
    assert.deepEqual(m.asked.map((a) => a.name), ['start.json', 'start.json', 'start.json', 'start.json', 'start.json', 'machine.json', 'end.json']); assert.deepEqual(m.names(), ['files/start.json', 'files/machine.json', 'files/end.json']);
  }
  { // a place that refuses: said once, nothing more is recorded or sent, and the app goes on
    const m = make({ answers: [{ refused: 404 }] }); m.run.drawn({ backend: m.backend, memory, gpu }); await m.run.settled();
    m.at(1); m.at(2); m.run.printed(1, 'a line\n'); await m.run.end({ code: 0 }); m.run.leave();
    assert.deepEqual(m.lines.slice(1), ['debug run: http://a.place refused files/start.json (404: is it tools/serve.mjs --runs?): nothing more is recorded']); assert.equal(m.asked.length, 1); assert.equal(m.got.length, 0);
  }
  { // a run of that name is there: the two are not made one
    const m = make({ query: 'SW_DEBUG_RUN=20261231-010203-abcdef', answers: [{ kept: true, there: true }] }); await m.run.settled(); m.run.drawn({ backend: m.backend, memory, gpu }); await m.run.end({ code: 0 });
    assert.deepEqual(m.lines.slice(1), ['debug run: http://a.place has a run named 20261231-010203-abcdef already: nothing more is recorded']); assert.equal(m.asked.length, 1);
    // (any other file that was there is the same file, sent twice: its first answer was lost)
    const n = make({ answers: [{ kept: true, there: false }, { kept: true, there: true }] }); await n.run.end({ code: 0 }); assert.equal(n.lines.at(-1), `debug run ${n.run.run}: all of it is sent`);
  }
  { // a place that gives no answer: the app's end waits for it only so long, and what is left is said; more files than may wait end the recording
    const m = make({ send: () => new Promise(() => {}), patience: 30, every: 1 }); m.run.drawn({ backend: m.backend, memory, gpu });
    const t0 = Date.now(); await m.run.end({ code: 0 }); assert(Date.now() - t0 < 2000); assert.match(m.lines.at(-1), /^debug run \S+: not all of it is sent \(\d+ files are left\)$/);
    const n = make({ send: () => new Promise(() => {}), every: 1 }); n.run.drawn({ backend: n.backend, memory, gpu });
    await until(() => n.lines.length > 1, 8000); assert.deepEqual(n.lines.slice(1), ['debug run: http://a.place does not take the files: nothing more is recorded']); n.at(5); n.run.printed(1, 'x\n');
  }
  { // what its place throws ends the recording, never the app
    const m = make({ send: async () => { throw new Error('a broken place'); } }); await m.run.settled(); m.at(1); await m.run.end({ code: 0 }); assert.deepEqual(m.lines.slice(1), ['debug run: a broken place: nothing more is recorded']);
  }
  { // a page that is left while its app runs: the run's end goes at once, in a request that outlives the page; then what is left
    const m = make(); m.run.drawn({ backend: m.backend, memory, gpu }); m.at(10); m.at(20); m.run.printed(1, 'a line\nhalf'); await m.run.settled(); m.clock.t = 3500;
    const before = m.asked.length; m.run.leave(); const first = m.asked[before]; assert.equal(first.name, 'end.json'); assert.deepEqual(first.options, { keepalive: true });
    await m.run.settled(); const e = json(m.got.find((f) => f.name === 'end.json')); assert.equal(e.left, true); assert.equal(e.code, null); assert.equal(e.seconds, 2.5);
    assert.deepEqual(m.names().slice(-3).sort(), ['files/end.json', 'files/log-000001.txt.gz', 'samples/000001.json.gz']); assert.equal(m.got.filter((f) => f.name === 'end.json').length, 1);
    m.run.leave(); await m.run.end({ code: 0 }); await m.run.settled(); assert.equal(m.got.filter((f) => f.name === 'end.json').length, 1);
  }
  { // a log longer than a part holds: its lines are counted, and those left out said; a line without end is cut
    const m = make(); m.run.printed(1, `${'a line\n'.repeat(20_010)}`); m.run.printed(1, 'y'.repeat(70_000)); await m.run.end({ code: 0 });
    const log = text(m.got.find((f) => f.name === 'log-000001.txt.gz')).split('\n'), e = json(m.got.at(-1)); assert.equal(log.length, 20_001); assert.deepEqual(e.log, { lines: 20_011, left_out: 11 });
  }

  { // the page's own server keeps the run, as a collector does; the reader reads it; a server that keeps none refuses it
    const runs = path.join(top, 'runs'), web = path.join(top, 'web'); fs.mkdirSync(web); fs.writeFileSync(path.join(web, 'index.html'), 'a page');
    const serve = (...more) => new Promise((go, no) => {
      const out = [], child = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), '0', web, ...more], { stdio: ['ignore', 'pipe', 'pipe', 'ipc'] });
      child.stdout.on('data', (d) => out.push(String(d))); child.stderr.on('data', (d) => out.push(String(d))); child.once('message', (m) => go({ child, out, origin: `http://127.0.0.1:${m.port}` })); child.once('exit', (c) => no(new Error(`serve ended with ${c}: ${out.join('')}`)));
    });
    const here = await serve('--runs', runs), other = await serve();
    try {
      const lines = [], clock = { t: 0 }, backend = back();
      const run = openPageRun({ q: new URLSearchParams('SW_DEBUG_RUN=1&SW_DEBUG_TAGS=test=page&power=ac'), origin: here.origin, about, say: (s) => lines.push(s), now: () => clock.t, nav, screen: null, every: 3_600_000 });
      run.drawn({ backend, memory, gpu }); for (let t = 100; t <= 1100; t += 10) { clock.t = t; run.frame(); } run.printed(1, 'a line of the app\n'); backend.presents = 101; clock.t = 1200; await run.end({ code: 0 });
      assert.equal(lines.at(-1), `debug run ${run.run}: all of it is sent`);
      const folder = path.join(runs, run.run), r = readRun(folder), words = said(folder).join('\n');
      assert.deepEqual(fs.readdirSync(path.join(folder, 'files')).sort(), ['end.json', 'gpu.json', 'log-000001.txt.gz', 'machine.json', 'start.json']); assert.equal(r.samples.length, 1); assert.equal(r.start.page, true);
      assert.match(words, /^an app {3}test=page {2}a gpu \(webgpu, ray queries: no\) {2}a system, in a page {2}on power /); assert.match(words, /frames +100 in 1\.0 s: 100\.0 a second/); assert.match(words, /the app's memory 0\.0 GiB/); assert.match(words, /ended with 0 after 1\.2 s/);
      await until(() => here.out.join('').includes(`debug run: ${folder} is whole: node tools/debug-run.mjs ${folder}`));
      // the page's files as before; a run's address answers as a collector's does: to a page of another address, and to what is no run's
      assert.equal(await (await fetch(`${here.origin}/index.html`)).text(), 'a page'); assert.equal((await fetch(`${here.origin}/runs/x`)).status, 404);
      const at = `${here.origin}/runs/${run.run}/files/more.txt`;
      assert.equal((await fetch(at, { method: 'PUT', body: 'x', headers: { origin: 'http://elsewhere.example' } })).status, 403); assert.equal((await fetch(at, { method: 'GET' })).status, 405);
      assert.equal((await fetch(at, { method: 'PUT', body: 'x', headers: { origin: here.origin } })).status, 201); assert.equal((await fetch(at, { method: 'PUT', body: 'y' })).status, 200); assert.equal(fs.readFileSync(path.join(folder, 'files/more.txt'), 'utf8'), 'x');
      // a page that was left
      const gone = openPageRun({ q: new URLSearchParams('SW_DEBUG_RUN=1'), origin: here.origin, about, say() {}, now: () => clock.t, nav: {}, screen: null }); gone.drawn({ backend, memory, gpu }); await gone.settled(); clock.t += 2000; gone.leave(); await gone.settled();
      await until(() => fs.existsSync(path.join(runs, gone.run, 'samples/000001.json.gz'))); assert.match(said(path.join(runs, gone.run)).join('\n'), /ended when its page was left, after 2\.0 s/);
      // a server that keeps no runs
      const no = [], lost = openPageRun({ q: new URLSearchParams('SW_DEBUG_RUN=1'), origin: other.origin, about, say: (s) => no.push(s), nav: {}, screen: null }); await lost.end({ code: 0 });
      assert.deepEqual(no.slice(1), [`debug run: ${other.origin} refused files/start.json (404: is it tools/serve.mjs --runs?): nothing more is recorded`]);
    } finally { here.child.kill(); other.child.kill(); }
    // --runs without its folder
    const bad = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), '0', web, '--runs'], { stdio: ['ignore', 'ignore', 'pipe'] }); let err = ''; bad.stderr.on('data', (d) => { err += d; });
    assert.equal(await new Promise((go) => bad.on('close', go)), 2); assert.match(err, /serve: --runs <folder>/);
  }
  console.log('a debug run of a page: its files in order and once, the power, the marks and the log, a place that puts off, refuses, has the run or gives no answer, a page that is left; and the run as the page\'s server keeps it and the reader reads it');
} finally { fs.rmSync(top, { recursive: true, force: true }); }
