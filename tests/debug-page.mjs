// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-page.mjs: the debug run of a game in a page (web/debug/page.js, docs/debug-runs.md): what it makes and in which
// order, what it does with a place's answers, and the run as tools/serve.mjs --runs keeps it and tools/debug-run.mjs reads it.
// With a clock, a back end and a browser made up here: no Chrome, no GPU, no app.
import assert from 'node:assert/strict'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib';
import { spawn } from 'node:child_process'; import { fileURLToPath } from 'node:url';
import { LINES, LOG, LONG, PATIENCE, QUEUE, openPageRun } from '../web/debug/page.js'; import { RUN } from '../web/debug/names.js';
import { EVERY, MOST } from '../web/debug/record.js'; import { put } from '../web/debug/put.js';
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
  // (the numbers docs/debug-runs.md says: a sample every 10 s or 65,536 frames, a part of the log every 30 s or 20,000 lines,
  // 256 files that may wait, 10 s for the place at the app's end, a long frame from 50 ms)
  assert.deepEqual([LONG, EVERY, MOST, LOG, LINES, QUEUE, PATIENCE], [50, 10_000, 65_536, 30_000, 20_000, 256, 10_000]);
  { // a run: what was started, the power, what draws it, its samples, what was printed, its end: each file once, in the order made
    const m = make({ query: 'SW_DEBUG_RUN=1&SW_DEBUG_TAGS=test=one,host=page&power=battery&scale=2&SW_CLOCK=16667&SW_SAVES=x&SW_GPU_BACKEND=metal&SW_GPU_HITCHES=5&mark=loaded=^level \\d&mark=never=xyz', most: 4 });   // (what the native host alone reads is no setting of a page's run)
    assert.match(m.run.run, RUN); assert.equal(m.run.long, 50); assert.deepEqual(m.lines, [`debug run ${m.run.run}: its files go to http://a.place`]);
    m.clock.t = 1100; m.run.drawn({ backend: m.backend, memory, gpu });
    m.run.printed(1, 'starting\nlevel 1 of /Users/somebody/x\r\nhalf a '); m.clock.t = 1150; m.run.printed(1, 'line\n'); m.run.printed(2, 'the page says\n');
    m.at(200); m.at(203.333); m.at(206.666); m.at(209.999); m.backend.presents = 4; m.clock.t = 1300; m.run.printed(1, 'no line break at the end');
    await m.run.end({ code: 0 });
    // (the power comes when the browser says it: here, at the end)
    assert.deepEqual(m.names(), ['files/start.json', 'files/gpu.json', 'samples/000001.json.gz', 'samples/000002.json.gz', 'files/log-000001.txt.gz', 'files/machine.json', 'files/end.json']);
    assert(m.asked.every((a) => a.run === m.run.run && a.place.url === 'http://a.place' && a.place.key === null));
    const [start, drawn, sample, lastSample, log, machine, end] = m.got; assert.equal(json(lastSample).last, true); assert.equal(json(lastSample).total.presents, 4);
    assert.equal(json(sample).from, 100); assert.equal(json(sample).to, 210); assert.equal(json(lastSample).from, 210); assert.equal(json(lastSample).to, 300);   // (a sample is of the time since the one before; the first, since the app opened its GPU)
    assert.deepEqual({ ...json(start), began: null }, { format: 'pisco-debug-run', version: 1, began: null, tags: { test: 'one', host: 'page' }, app: { name: 'an app' }, args: ['/Users/~/a game', '--x'], page: true,
      settings: { SW_CLOCK: '16667', scale: '2' }, computer: { system: 'a system', agent: 'a browser', threads: 8, memory: 4 * 2 ** 30, screen: [800, 600], ratio: null } });
    assert.deepEqual(json(machine), { power: { source: 'battery', percent: null } }); assert.deepEqual(json(drawn), { at: 100, ...gpu });
    const s = json(sample); assert.deepEqual(s.frames, { from: 200, each: [333, 334, 333] }); assert.equal(s.last, undefined); assert.deepEqual(s.memory, { process: null, heap: null, app: 65536 }); assert.equal(s.page, undefined); assert.equal(s.cpu, undefined);
    assert.equal(text(log), '100\t1\tstarting\n100\t1\tlevel 1 of /Users/~/x\n150\t1\thalf a line\n150\t2\tthe page says\n300\t1\tno line break at the end\n');
    const e = json(end); assert.deepEqual({ ...e, ended: null }, { ended: null, code: 0, signal: null, seconds: 0.3, marks: [{ name: 'loaded', at: 100 }], log: { lines: 5, left_out: 0 }, added: [], power: { source: 'battery', percent: null } });
    assert.equal(m.lines.at(-1), `debug run ${m.run.run}: all of it is sent`); assert.equal(m.lines.length, 2);
    // after its end nothing more is made: a page may go on drawing, and no sample follows the last
    m.run.printed(1, 'late\n'); for (let i = 0; i < 9; i++) m.run.frame(); m.run.hidden(); m.run.leave(); await m.run.end({ code: 1 }); await m.run.settled(); assert.equal(m.got.length, 7);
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
  { // the settings kept are the page's own list, masked as the arguments are; the system is what the browser calls it now
    const names = ['SW_CLOCK', 'SW_PACE', 'SW_ENVIRON', 'scale', 'aniso', 'present', 'pipelines', 'warmup', 'foresight', 'pieces', 'storage', 'without', 'pace', 'hitches'];
    const m = make({ query: `SW_DEBUG_RUN=1&${names.map((k) => `${k}=${k === 'SW_ENVIRON' ? 'HOME%3D/Users/somebody/x' : 'v'}`).join('&')}&stats=1&SW_WINDOW=1&SW_GPU_HITCHES=5`, nav: { ...nav, userAgentData: { platform: 'its platform' } } }); await m.run.end({ code: 0 });
    const s = json(m.got[0]); assert.deepEqual(Object.keys(s.settings).sort(), [...names].sort()); assert.equal(s.settings.SW_ENVIRON, 'HOME=/Users/~/x'); assert.equal(s.settings.without, 'v'); assert.equal(s.computer.system, 'its platform');
  }
  { // the power the address says wins over the browser's: whoever wrote it knows
    const m = make({ query: 'SW_DEBUG_RUN=1&power=ac', nav: { getBattery: async () => ({ charging: false, level: 0.5 }) } }); await m.run.end({ code: 0 }); assert.deepEqual(json(m.got.at(-1)).power, { source: 'ac', percent: null }); assert.deepEqual(json(m.got.at(-2)), { power: { source: 'ac', percent: null } });
  }
  { // a mark is of the app's lines and of the page's; a line longer than 65,536 characters is cut there, with its end or without; of an app that failed, its last 20 lines
    const m = make({ query: `SW_DEBUG_RUN=1&mark=said=^the page&mark=${'a'.repeat(32)}=x` }); m.run.printed(2, 'the page says\n'); m.run.printed(1, `${'y'.repeat(70_000)}\n`); m.run.printed(1, 'z'.repeat(70_000)); for (let i = 0; i < 25; i++) m.run.printed(1, `line ${i}\n`); await m.run.end({ code: 1 });
    const log = text(m.got.find((f) => f.name === 'log-000001.txt.gz')).trimEnd().split('\n').map((l) => l.split('\t')), e = json(m.got.at(-1));
    assert.deepEqual(log.slice(0, 4).map((l) => [l[1], l[2].length]), [['2', 13], ['1', 65_536], ['1', 65_536], ['1', 6]]); assert.deepEqual(e.marks, [{ name: 'said', at: 0 }]); assert.equal(e.last.length, 20); assert.equal(e.last[0], 'line 5'); assert.equal(e.last.at(-1), 'line 24'); assert.equal(e.log.lines, 28);
  }
  { // the log comes in parts by the clock, each under its own number, and none when nothing was printed
    const m = make({ parts: 15 }); m.run.printed(1, 'one\n'); await until(() => m.names().includes('files/log-000001.txt.gz')); await new Promise((go) => setTimeout(go, 60)); m.run.printed(1, 'two\n'); await until(() => m.names().includes('files/log-000002.txt.gz'));
    await m.run.end({ code: 0 }); assert.deepEqual(m.got.filter((f) => f.name.startsWith('log-')).map((f) => [f.name, text(f)]), [['log-000001.txt.gz', '0\t1\tone\n'], ['log-000002.txt.gz', '0\t1\ttwo\n']]);
  }
  { // what the address has wrong: the run does not begin (nor the app: the page says it and ends)
    assert.doesNotThrow(() => make({ query: 'SW_DEBUG_RUN=20261231-010203-abcdef&power=battery' }));
    for (const [query, why] of [['SW_DEBUG_RUN=myrun', /SW_DEBUG_RUN=myrun: 1, or a run's own name \(as \d{8}-\d{6}-[a-z0-9]+\)/], ['SW_DEBUG_RUN=0', /SW_DEBUG_RUN=0: 1, or/], ['SW_DEBUG_RUN=true', /SW_DEBUG_RUN=true/], ['SW_DEBUG_RUN=1&power=usb', /power=usb: ac or battery/], ['SW_DEBUG_RUN=1&power=', /power=: ac or battery/], [`SW_DEBUG_RUN=1&mark=${'a'.repeat(33)}=x`, /<name>=<pattern>/],
      ['SW_DEBUG_RUN=1&SW_DEBUG_TAGS=Rays', /SW_DEBUG_TAGS/], ['SW_DEBUG_RUN=1&mark=loaded', /mark=loaded: <name>=<pattern>/], ['SW_DEBUG_RUN=1&mark=a=(', /mark=a=\(: /], ['SW_DEBUG_RUN=1&mark=A=x', /<name>=<pattern>/]]) assert.throws(() => make({ query }), why, query);
  }
  { // a place that puts a file off is asked again for the same file, after what it said, and the order holds
    const m = make({ answers: [{ later: true, wait: 7 }, { later: true, wait: null }, { later: true, wait: null }, { later: true, wait: 600 }] });
    await m.run.end({ code: 0 }); assert.deepEqual(m.slept, [7000, 1000, 2000, 60_000]);
    // (after a file that was kept, the wait begins at a second again)
    const again = make({ answers: [{ later: true, wait: null }, { later: true, wait: null }, { kept: true }, { later: true, wait: null }] }); await again.run.end({ code: 0 }); assert.deepEqual(again.slept, [1000, 2000, 1000]);
    assert.deepEqual(m.asked.map((a) => a.name), ['start.json', 'start.json', 'start.json', 'start.json', 'start.json', 'machine.json', 'end.json']); assert.deepEqual(m.names(), ['files/start.json', 'files/machine.json', 'files/end.json']);
  }
  { // a place that refuses: said once, nothing more is recorded or sent, and the app goes on
    const m = make({ answers: [{ refused: 404 }] }); m.run.drawn({ backend: m.backend, memory, gpu }); await m.run.settled();
    m.at(1); m.at(2); m.run.printed(1, 'a line\n'); await m.run.end({ code: 0 }); m.run.leave();
    assert.deepEqual(m.lines.slice(1), ['debug run: http://a.place refused files/start.json (404: is it tools/serve.mjs --runs?): nothing more is recorded']); assert.equal(m.asked.length, 1); assert.equal(m.got.length, 0);
    // (nor when its page is hidden or left: no end goes to a place that refused the run, or that has another of its name)
    for (const answers of [[{ refused: 404 }], [{ kept: true, there: true }]]) { const n = make({ answers }); await n.run.settled(); n.run.printed(1, 'a line\n'); n.run.hidden(); n.run.leave(); await n.run.settled(); assert.equal(n.asked.length, 1); }
    // a server that is asked by a name it takes no runs under says so, and the page says what names it takes them under
    const named = make({ answers: [{ refused: 421 }] }); await named.run.settled(); assert.deepEqual(named.lines.slice(1), ["debug run: http://a.place refused files/start.json (421: its server takes runs as 127.0.0.1, localhost or a tailnet's name only): nothing more is recorded"]);
  }
  { // a run of that name is there: the two are not made one
    const m = make({ query: 'SW_DEBUG_RUN=20261231-010203-abcdef', answers: [{ kept: true, there: true }] }); await m.run.settled(); m.run.drawn({ backend: m.backend, memory, gpu }); await m.run.end({ code: 0 });
    assert.deepEqual(m.lines.slice(1), ['debug run: http://a.place has a run named 20261231-010203-abcdef already: nothing more is recorded']); assert.equal(m.asked.length, 1);
    // (any other file that was there is the same file, sent twice: its first answer was lost)
    const n = make({ answers: [{ kept: true, there: false }, { kept: true, there: true }] }); await n.run.end({ code: 0 }); assert.equal(n.lines.at(-1), `debug run ${n.run.run}: all of it is sent`);
  }
  { // the first file's answer was lost, and the place has it when asked again: it is this page's own, and the run goes on
    const m = make({ answers: [{ later: true, wait: null }, { kept: true, there: true }] }); await m.run.end({ code: 0 }); assert.equal(m.lines.at(-1), `debug run ${m.run.run}: all of it is sent`); assert.deepEqual(m.names(), ['files/start.json', 'files/machine.json', 'files/end.json']);
    // a later file too large for the place is left out, said, and the rest goes on; any other refusal ends the recording, and does not blame the server's options
    const big = make({ answers: [{ kept: true }, { refused: 413 }] }); big.run.printed(1, 'a line\n'); await big.run.end({ code: 0 }); assert.deepEqual(big.names(), ['files/start.json', 'files/machine.json', 'files/end.json']);
    assert.match(big.lines[1], /^debug run: http:\/\/a\.place takes no file as large as files\/log-000001\.txt\.gz \(\d+ bytes\): it is left out$/); assert.equal(big.lines.at(-1), `debug run ${big.run.run}: all of it is sent`);
    const shut = make({ answers: [{ kept: true }, { refused: 507 }] }); shut.run.printed(1, 'a line\n'); await shut.run.end({ code: 0 }); assert.deepEqual(shut.lines.slice(1), ['debug run: http://a.place refused files/log-000001.txt.gz (507): nothing more is recorded']);
    const first = make({ answers: [{ refused: 413 }] }); await first.run.end({ code: 0 }); assert.match(first.lines[1], /refused files\/start\.json \(413: is it tools\/serve\.mjs --runs\?\): nothing more is recorded/);
  }
  { // a mark's pattern as the address has it: a "+" is a "+"; more moments than are kept are counted
    const m = make({ query: 'SW_DEBUG_RUN=1', search: '?SW_DEBUG_RUN=1&mark=report=frames:%20\\d+%20in&x=1&mark=any=^a+$' }); m.run.printed(1, 'frames: 1234 in 10 s\naaa\na a\n'); await m.run.end({ code: 0 });
    assert.deepEqual(json(m.got.at(-1)).marks.map((x) => x.name), ['report', 'any']); assert.equal(json(m.got.at(-1)).marks_left_out, undefined);
    assert.throws(() => make({ search: '?mark=a=(' }), /mark=a=\(: /); assert.throws(() => make({ search: '?mark=%E0%A4%A' }), /<name>=<pattern>/);
    const many = make({ query: 'SW_DEBUG_RUN=1&mark=m=^line' }); many.run.printed(1, 'line\n'.repeat(4100)); await many.run.end({ code: 0 }); const e = json(many.got.at(-1)); assert.equal(e.marks.length, 4096); assert.equal(e.marks_left_out, 4);
  }
  { // the power at the end is read again; a browser that does not answer then holds the end a second, and the end has what was known
    let n = 0; const m = make({ nav: { getBattery: async () => (n++ ? { charging: false, level: 0.35 } : { charging: true, level: 0.9 }) } }); await m.run.settled(); await m.run.end({ code: 0 });
    assert.deepEqual(json(m.got.find((f) => f.name === 'machine.json')), { power: { source: 'ac', percent: 90 } }); assert.deepEqual(json(m.got.at(-1)).power, { source: 'battery', percent: 35 });
    let k = 0; const slow = make({ nav: { getBattery: () => (k++ ? new Promise(() => {}) : Promise.resolve({ charging: true, level: 0.5 })) } }); await slow.run.settled(); const t0 = Date.now(); await slow.run.end({ code: 0 });
    assert(Date.now() - t0 >= 900 && Date.now() - t0 < 4000, String(Date.now() - t0)); assert.deepEqual(json(slow.got.at(-1)).power, { source: 'ac', percent: 50 });
  }
  { // who runs the page stops it while the app runs: the run has its last sample, its log and an end that says so
    const m = make(); m.run.drawn({ backend: m.backend, memory, gpu }); m.at(10); m.at(20); m.run.printed(1, 'a line\n'); await m.run.end({ stopped: true });
    const e = json(m.got.at(-1)); assert.equal(e.stopped, true); assert.equal(e.code, null); assert.equal(json(m.got.find((f) => f.kind === 'samples')).last, true); assert.deepEqual(e.last, ['a line']);
    assert.equal(json((await (async () => { const x = make(); await x.run.end({ code: 0 }); return x; })()).got.at(-1)).stopped, undefined);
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
  { // a page that is hidden sends what it has, and goes on: a sample that is not the last, the log so far
    const m = make(); m.run.drawn({ backend: m.backend, memory, gpu }); m.at(10); m.at(20); m.run.printed(1, 'a line\n'); m.run.hidden(); await m.run.settled();
    assert.deepEqual(m.names(), ['files/start.json', 'files/gpu.json', 'samples/000001.json.gz', 'files/log-000001.txt.gz', 'files/machine.json']); assert.equal(json(m.got[2]).last, undefined); assert.equal(json(m.got[2]).frames.each.length, 1); assert.equal(text(m.got[3]), '20\t1\ta line\n');
    m.at(30); m.run.printed(1, 'another\n'); m.run.hidden(); m.run.hidden(); await m.run.end({ code: 0 }); const names = m.names();
    assert.deepEqual(names.filter((x) => x.startsWith('samples/')), ['samples/000001.json.gz', 'samples/000002.json.gz', 'samples/000003.json.gz', 'samples/000004.json.gz']); assert.deepEqual(names.filter((x) => x.includes('log-')), ['files/log-000001.txt.gz', 'files/log-000002.txt.gz']); assert.equal(json(m.got.at(-1)).log.lines, 2);
  }
  { // a left page's end is small enough for a request that outlives the page, whatever the run held: its last moments and lines
    const m = make({ query: 'SW_DEBUG_RUN=1&mark=m=^line&power=battery' }); await m.run.settled(); m.run.printed(1, 'line\n'.repeat(4100)); m.run.printed(1, `${'y'.repeat(60_000)}\n`.repeat(25)); m.run.leave();
    const sent = m.asked.find((a) => a.name === 'end.json' && a.options.keepalive), e = json(m.got.find((f) => f.name === 'end.json')), bytes = m.got.find((f) => f.name === 'end.json').bytes.length;
    assert(sent); assert(bytes < 60_000, String(bytes)); assert.equal(e.marks.length, 512); assert.equal(e.marks_left_out, 4 + 4096 - 512); assert.equal(e.marks.at(-1).at, e.marks[0].at); assert.equal(e.last.length, 20); assert.equal(e.last[0], `${'y'.repeat(200)} (59800 more)`);
    assert.deepEqual(e.power, { source: 'battery', percent: null }); assert.equal(e.left, true); assert.deepEqual(e.log, { lines: 4125, left_out: e.log.left_out });
  }
  { // a page that is left while its app runs: the run's end goes at once, in a request that outlives the page; then what is left
    const m = make(); m.run.drawn({ backend: m.backend, memory, gpu }); m.at(10); m.at(20); m.run.printed(1, 'a line\nhalf'); await m.run.settled(); m.clock.t = 3500;
    const before = m.asked.length; m.run.leave(); const first = m.asked[before]; assert.equal(first.name, 'end.json'); assert.deepEqual(first.options, { keepalive: true });
    await m.run.settled(); const e = json(m.got.find((f) => f.name === 'end.json')); assert.equal(e.left, true); assert.equal(e.code, null); assert.equal(e.seconds, 2.5); assert.deepEqual(e.last, ['a line', 'half']); assert.equal(e.power, null); assert.equal(e.log.lines, 2);   // (its line without an end too)
    assert.equal(text(m.got.find((f) => f.name === 'log-000001.txt.gz')), '20\t1\ta line\n2500\t1\thalf\n');
    assert.deepEqual(m.names().slice(-3).sort(), ['files/end.json', 'files/log-000001.txt.gz', 'samples/000001.json.gz']); assert.equal(m.got.filter((f) => f.name === 'end.json').length, 1);
    m.run.leave(); await m.run.end({ code: 0 }); await m.run.settled(); assert.equal(m.got.filter((f) => f.name === 'end.json').length, 1);
  }
  { // one file to a place: a request that outlives its page has no time limit of its own, and any other has one; what a page is told of a redirect is asked again
    const calls = [], fake = (status) => async (url, o) => { calls.push({ url, o }); return { status, headers: new Headers(), arrayBuffer: async () => new ArrayBuffer(0) }; }, at = { run: '20261231-010203-abcdef', kind: 'files', name: 'end.json' };
    assert.deepEqual(await put({ url: 'http://a.place', key: null }, at, new Uint8Array(3), { fetch: fake(201), keepalive: true }), { kept: true, there: false });
    assert.equal(calls[0].url, 'http://a.place/runs/20261231-010203-abcdef/files/end.json'); assert.equal(calls[0].o.keepalive, true); assert.equal(calls[0].o.signal, undefined);
    await put({ url: '', key: null }, at, new Uint8Array(3), { fetch: fake(201) }); assert.equal(calls[1].o.keepalive, undefined); assert(calls[1].o.signal instanceof AbortSignal);
    assert.deepEqual(await put({ url: '', key: null }, at, new Uint8Array(3), { fetch: fake(0) }), { later: true, wait: null, why: 'it sends elsewhere' });
  }
  { // a log longer than a part holds: its lines are counted, and those left out said; a line without end is cut
    const m = make(); m.run.printed(1, `${'a line\n'.repeat(20_010)}`); m.run.printed(1, 'y'.repeat(70_000)); await m.run.end({ code: 0 });
    const log = text(m.got.find((f) => f.name === 'log-000001.txt.gz')).split('\n'), e = json(m.got.at(-1)); assert.equal(log.length, 20_001); assert.deepEqual(e.log, { lines: 20_011, left_out: 11 });
    // (a part has a size too: 4 MiB of lines, so that no place refuses it for its size; after it is sent the next begins empty)
    const wide = make(); wide.run.printed(1, `${'z'.repeat(65_536)}\n`.repeat(70)); wide.run.hidden(); wide.run.printed(1, 'after\n'); await wide.run.end({ code: 0 });
    const parts = wide.got.filter((f) => f.name.startsWith('log-')).map((f) => text(f).split('\n').length - 1); assert.deepEqual(parts, [64, 1]); assert.deepEqual(json(wide.got.at(-1)).log, { lines: 71, left_out: 6 });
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
      run.drawn({ backend, memory: { buffer: { byteLength: 3 * 2 ** 29 } }, gpu }); for (let t = 100; t <= 1100; t += 10) { clock.t = t; run.frame(); } run.printed(1, 'a line of the app\n'); backend.presents = 101; clock.t = 1200; await run.end({ code: 0 });
      assert.equal(lines.at(-1), `debug run ${run.run}: all of it is sent`);
      const folder = path.join(runs, run.run), r = readRun(folder), words = said(folder).join('\n');
      assert.deepEqual(fs.readdirSync(path.join(folder, 'files')).sort(), ['end.json', 'gpu.json', 'log-000001.txt.gz', 'machine.json', 'start.json']); assert.equal(r.samples.length, 1); assert.equal(r.start.page, true);
      assert.match(words, /^an app {3}test=page {2}a gpu \(webgpu, ray queries: no\) {2}a system, in a page {2}on power /); assert.match(words, /frames +100 in 1\.0 s: 100\.0 a second/); assert.match(words, /the app's memory 1\.5 GiB/); assert.match(words, /ended with 0 after 1\.2 s/);
      await until(() => here.out.join('').includes(`debug run: ${folder} has its end: node tools/debug-run.mjs ${folder}`));
      // the page's files as before; a run's address answers as a collector's does: to a page of another address, and to what is no run's
      assert.equal(await (await fetch(`${here.origin}/index.html`)).text(), 'a page'); assert.equal((await fetch(`${here.origin}/runs/x`)).status, 404);
      const at = `${here.origin}/runs/${run.run}/files/more.txt`;
      assert.equal((await fetch(at, { method: 'PUT', body: 'x', headers: { origin: 'http://elsewhere.example' } })).status, 403); assert.equal((await fetch(at, { method: 'GET' })).status, 405);
      assert.equal((await fetch(at, { method: 'PUT', body: 'x', headers: { origin: here.origin } })).status, 201); assert.equal((await fetch(at, { method: 'PUT', body: 'y' })).status, 200); assert.equal(fs.readFileSync(path.join(folder, 'files/more.txt'), 'utf8'), 'x');
      assert.equal(here.out.join('').split(`${folder} has its end`).length - 1, 1);   // (said of a run's end, not of each file)
      // a page that was left
      const gone = openPageRun({ q: new URLSearchParams('SW_DEBUG_RUN=1'), origin: here.origin, about, say() {}, now: () => clock.t, nav: {}, screen: null }); gone.drawn({ backend, memory, gpu }); await gone.settled(); clock.t += 2000; gone.leave(); await gone.settled();
      await until(() => fs.existsSync(path.join(runs, gone.run, 'samples/000001.json.gz'))); assert.match(said(path.join(runs, gone.run)).join('\n'), /ended when its page was left, after 2\.0 s/);
      // (a page left before its first sample came: what it drew is not there, and the reader says so; one that never drew lost nothing)
      const bare = path.join(top, 'bare'); fs.cpSync(path.join(runs, gone.run), bare, { recursive: true }); fs.rmSync(path.join(bare, 'samples'), { recursive: true }); assert(said(bare)[0].endsWith('(cut short)'), said(bare)[0]);
      fs.rmSync(path.join(bare, 'files/gpu.json')); assert(!said(bare)[0].includes('cut short'));
      // one that was stopped while its app ran
      const cut = openPageRun({ q: new URLSearchParams('SW_DEBUG_RUN=1'), origin: here.origin, about, say() {}, now: () => clock.t, nav: {}, screen: null }); cut.drawn({ backend, memory, gpu }); clock.t += 3000; await cut.end({ stopped: true });
      assert.match(said(path.join(runs, cut.run)).join('\n'), /ended when it was stopped, after 3\.0 s/); assert(!said(path.join(runs, cut.run))[0].includes('cut short'));
      // a server that keeps no runs
      const no = [], lost = openPageRun({ q: new URLSearchParams('SW_DEBUG_RUN=1'), origin: other.origin, about, say: (s) => no.push(s), nav: {}, screen: null }); await lost.end({ code: 0 });
      assert.deepEqual(no.slice(1), [`debug run: ${other.origin} refused files/start.json (404: is it tools/serve.mjs --runs?): nothing more is recorded`]);
    } finally { here.child.kill(); other.child.kill(); }
    // --runs without its folder
    const bad = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), '0', web, '--runs'], { stdio: ['ignore', 'ignore', 'pipe'] }); let err = ''; bad.stderr.on('data', (d) => { err += d; });
    assert.equal(await new Promise((go) => bad.on('close', go)), 2); assert.match(err, /serve: --runs <folder>/);
    // a folder of runs inside what is served: refused, since what a page put there would come back as a page
    const ends = (args) => new Promise((go) => { const c = spawn(process.execPath, args, { stdio: ['ignore', 'ignore', 'pipe'] }); let e = ''; c.stderr.on('data', (d) => { e += d; }); c.on('close', (code) => go({ code, e })); });
    for (const inside of [path.join(web, 'taken'), web, path.join(web, 'a', '..', 'b', 'c')]) { const r = await ends([path.join(root, 'tools/serve.mjs'), '0', web, '--runs', inside]); assert.equal(r.code, 2, inside); assert.match(r.e, /is in .*web, which this server serves: a folder outside of it/); } assert(!fs.existsSync(path.join(web, 'taken')));
    if (process.platform !== 'win32') { fs.symlinkSync(web, path.join(top, 'by-link')); const r = await ends([path.join(root, 'tools/serve.mjs'), '0', web, '--runs', path.join(top, 'by-link', 'taken')]); assert.equal(r.code, 2); }
    // a kit has this server and none of tools/debug/ (packaging/kit.toml): it serves as before, and says so of --runs
    const kit = path.join(top, 'kit'), listed = fs.readFileSync(path.join(root, 'packaging/kit.toml'), 'utf8'); assert.match(listed, /"tools\/serve\.mjs"/); assert(!/"tools\/debug[/"]/.test(listed), 'the kit has tools/debug now: this case is for one that has not');
    fs.mkdirSync(path.join(kit, 'tools'), { recursive: true }); fs.copyFileSync(path.join(root, 'tools/serve.mjs'), path.join(kit, 'tools/serve.mjs')); fs.symlinkSync(path.join(root, 'web'), path.join(kit, 'web'), 'junction');
    const k = await new Promise((go, no) => { const c = spawn(process.execPath, [path.join(kit, 'tools/serve.mjs'), '0', web], { stdio: ['ignore', 'pipe', 'pipe', 'ipc'] }); let e = ''; c.stderr.on('data', (d) => { e += d; }); c.once('message', (m) => go({ c, port: m.port })); c.once('exit', (code) => no(new Error(`a kit's server ended with ${code}: ${e}`))); });
    try { assert.equal(await (await fetch(`http://127.0.0.1:${k.port}/index.html`)).text(), 'a page'); assert.equal((await fetch(`http://127.0.0.1:${k.port}/runs/20261231-010203-abcdef/files/start.json`, { method: 'PUT', body: '{}' })).status, 404); } finally { k.c.removeAllListeners('exit'); k.c.kill(); }
    const none = await ends([path.join(kit, 'tools/serve.mjs'), '0', web, '--runs', path.join(top, 'kit-runs')]); assert.equal(none.code, 2); assert.match(none.e, /serve: --runs needs tools\/debug\/ of a checkout \(ERR_MODULE_NOT_FOUND\): a kit's server takes no runs/);
  }
  console.log('a debug run of a page: its files in order and once, the power, the marks and the log, a place that puts off, refuses, has the run or gives no answer, a page that is left; and the run as the page\'s server keeps it and the reader reads it');
} finally { fs.rmSync(top, { recursive: true, force: true }); }
