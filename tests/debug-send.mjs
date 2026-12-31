// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-send.mjs: a debug run on its way (docs/debug-runs.md): the names and addresses (web/debug/names.js), the collector
// (tools/debug/collect.mjs) by the table the Worker answers too (tests/debug-addresses.json), one file to a place (web/debug/put.js),
// a run's files to its places (tools/debug/send.mjs), the launcher with a program made up here (tools/debug/launch.mjs), and the
// command line as a person types it (tools/debug.mjs, tools/debug-run.mjs). No GPU, no app.
import assert from 'node:assert/strict'; import fs from 'node:fs'; import http from 'node:http'; import net from 'node:net'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib';
import { spawn } from 'node:child_process'; import { fileURLToPath } from 'node:url';
import { addressOf, MOST, placeOf, RUN, runName } from '../web/debug/names.js'; import { put } from '../web/debug/put.js';
import { collector } from '../tools/debug/collect.mjs'; import { answered, away, filesOf, meantFor, meantOf, nameOf, placeAt, placesOf, runsIn, sendRun } from '../tools/debug/send.mjs';
import { added, launch, Log, marked } from '../tools/debug/launch.mjs'; import { nvidia, power } from '../tools/debug/machine.mjs';
import { between, readRun, said as saidOf } from '../tools/debug-run.mjs';

process.env.TZ = 'Asia/Tokyo';   // (a run's name is of UTC: where the zone is UTC, as on CI, a name of local time would pass too)
const top = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-debug-send-')), servers = [], begun = []; let made = 0;
const cliFile = fileURLToPath(new URL('../tools/debug.mjs', import.meta.url)), readerFile = fileURLToPath(new URL('../tools/debug-run.mjs', import.meta.url));
// a program of the repository, started as a person would: what it printed and how it ended. `during(child, out, err)`: told as it prints
const run = (file, args, { env = {}, during = null } = {}) => new Promise((go) => {
  const c = spawn(process.execPath, [file, ...args], { env: { ...process.env, ...env }, stdio: ['ignore', 'pipe', 'pipe'] }); let out = '', err = ''; begun.push(c);
  c.stdout.on('data', (b) => { out += b; during?.(c, out, err); }); c.stderr.on('data', (b) => { err += b; during?.(c, out, err); }); c.on('close', (code, signal) => go({ code, signal, out, err }));
});
const until = async (is, most = 15_000) => { const t = Date.now(); while (!is()) { if (Date.now() - t > most) throw new Error('waited too long'); await new Promise((r) => setTimeout(r, 20)); } };
// a request written by hand, for what no client would send: the status it got
const raw = (url, text) => new Promise((go, no) => { const u = new URL(url), c = net.connect(Number(u.port), u.hostname, () => c.write(text)); let got = ''; c.on('data', (b) => { got += b; }); c.on('close', () => go(Number(/^HTTP\/1\.1 (\d+)/.exec(got)?.[1] ?? 0))); c.on('error', no); });
const dir = () => { const d = path.join(top, String(made++)); fs.mkdirSync(d); return d; };
const listen = (server) => new Promise((go) => server.listen(0, '127.0.0.1', () => { servers.push(server); go(`http://127.0.0.1:${server.address().port}`); }));
// a request as curl would send it: a length that is not the body's, or none (fetch says neither)
const ask = (url, { method = 'PUT', bytes = 1, body = Buffer.alloc(bytes, 120), says = body.length } = {}) => new Promise((go, no) => {
  const r = http.request(url, { method, headers: says === null ? {} : { 'content-length': String(says) } }, (res) => { const got = []; res.on('data', (b) => got.push(b)); res.on('end', () => { r.destroy(); go({ status: res.statusCode, headers: res.headers, text: Buffer.concat(got).toString() }); }); });
  r.on('error', no); if (body.length) r.write(body); r.end();
});
const all = (d) => fs.readdirSync(d, { recursive: true }).filter((n) => fs.statSync(path.join(d, n)).isFile()).map((n) => n.split(path.sep).join('/')).sort();
// a run's folder as a recorder leaves it
const aRun = (folder, files = { 'files/start.json': JSON.stringify({ format: 'pisco-debug-run', version: 1, began: '2026-12-30T14:15:02.000Z', tags: {}, app: { name: 'an app' }, computer: { system: 'darwin' } }) }) => { for (const [n, text] of Object.entries(files)) { fs.mkdirSync(path.dirname(path.join(folder, n)), { recursive: true }); fs.writeFileSync(path.join(folder, n), text); } return folder; };
// a place made up here: answers each file by `how(key, n)` (n: how often it was asked for), and says what it was sent
const fake = (how = () => ({ kept: true })) => { const asked = [], times = new Map(); return { asked, send: async (place, at, bytes) => { const key = `${at.kind}/${at.name}`, n = (times.get(key) ?? 0) + 1; times.set(key, n); asked.push(`${place.name} ${at.run} ${key} ${bytes.length}`); return how(key, n, place); } }; };
const here = { url: 'https://a.place', name: 'a.place', key: null };

try {
  { // the names
    assert.equal(runName(new Date(Date.UTC(2026, 11, 30, 14, 15, 2)), [10, 1, 11, 2, 12, 35]), '20261230-141502-a1b2cz'); for (let i = 0; i < 50; i++) assert.match(runName(), RUN);
    assert.deepEqual(placeOf('/runs/20261230-141502-a1b2c3/samples/000001.json.gz'), { run: '20261230-141502-a1b2c3', kind: 'samples', name: '000001.json.gz' });
    assert.equal(addressOf({ run: '20261230-141502-a1b2c3', kind: 'files', name: 'end.json' }), '/runs/20261230-141502-a1b2c3/files/end.json');
    for (const bad of ['/runs/20261230-141502-a1b2c3/files/a.json\n', '/runs/20261230-141502-a1b2c3/files/', '/runs/20261230-141502-a1b2c3/files/.json', '/runs/2026123-141502-a1b2c3/files/a.json', 'runs/20261230-141502-a1b2c3/files/a.json']) assert.equal(placeOf(bad), null, bad);
  }
  { // the collector answers the table as the Worker does, keeps what it said it kept and nothing else
    const runs = dir(), said = [], url = await listen(collector({ runs, say: (s) => said.push(s) })), { requests } = JSON.parse(fs.readFileSync(new URL('./debug-addresses.json', import.meta.url), 'utf8'));
    for (const r of requests) assert.equal((await ask(url + r.path, r)).status, r.status, r.what);
    const kept = requests.filter((r) => r.status === 201).map((r) => r.path.replace(/^\/runs\//, '').replace(/\?.*/, '')).sort(); assert.deepEqual(all(runs), kept); assert(kept.length >= 7);
    assert.equal(fs.statSync(path.join(runs, '20261230-141502-table/samples/000001.json.gz')).size, 5);   // (the first, not the one sent again)
    assert.deepEqual(said, []);
    // the answers say what they are, and a refusal says how to do better
    const file = `${url}/runs/20261230-141502-other/files/a.json`, first = await ask(file, { body: Buffer.from('first') }), again = await ask(file, { body: Buffer.from('again, and longer') });
    assert.deepEqual([first.status, first.text, again.status, again.text], [201, 'Kept\n', 200, 'Already here\n']); assert.equal(fs.readFileSync(path.join(runs, '20261230-141502-other/files/a.json'), 'utf8'), 'first');
    assert.equal(first.headers['cache-control'], 'no-store'); assert.equal((await ask(file, { method: 'GET', bytes: 0, says: null })).headers.allow, 'PUT');
    assert.match((await ask(`${url}/runs/20261230-141502-other/samples/000001.json.gz`, { says: MOST.samples + 1 })).text, /At most 262144 bytes/);
    // two of one name at once: one is the file, the other was there
    const two = await Promise.all(['one', 'two'].map((t) => ask(`${url}/runs/20261230-141502-other/files/twice.json`, { body: Buffer.from(t) }))); assert.deepEqual(two.map((a) => a.status).sort(), [200, 201]);
    assert(['one', 'two'].includes(fs.readFileSync(path.join(runs, '20261230-141502-other/files/twice.json'), 'utf8')));
    // a sender that goes away in the middle leaves nothing
    await new Promise((go) => { const r = http.request(`${url}/runs/20261230-141502-other/files/half.json`, { method: 'PUT', headers: { 'content-length': '100000' } }); r.on('error', () => {}); r.write(Buffer.alloc(1000)); setTimeout(() => { r.destroy(); go(); }, 100); });
    await until(() => !all(runs).some((n) => n.includes('half') || n.endsWith('.part')));
    // the largest file again, as the sender sends it: it was there, and the answer comes though all of it was sent first
    assert.deepEqual(await put({ url, key: null }, { run: '20261230-141502-table', kind: 'files', name: 'large.bin' }, Buffer.alloc(MOST.files, 1)), { kept: true, there: true });
  }
  { // the collector's own answers: only the names it is asked by, only a page of its own address; no request ends it
    const runs = dir(), told = [], url = await listen(collector({ runs, hosts: ['collector.example:8460'], kept: (at) => told.push(`${at.run} ${at.kind}/${at.name}`) })), file = `${url}/runs/20261230-141502-names/files/`;
    const as = (name, headers) => new Promise((go, no) => { const r = http.request(file + name, { method: 'PUT', headers: { 'content-length': '1', ...headers } }, (res) => { res.resume(); res.on('end', () => go(res.statusCode)); }); r.on('error', no); r.end('x'); });
    assert.equal(await as('a.json', { host: 'rebound.example:8460' }), 421); assert.equal(await as('a.json', { host: 'collector.example:8460' }), 201); assert.equal(await as('b.json', { host: 'a-computer.tail0000.ts.net' }), 201); assert.equal(await as('c.json', { host: 'localhost:1' }), 201);
    assert.equal(await as('c.json', { host: 'localhost:1' }), 200); assert.equal(await as('d.json', { host: 'ts.net.rebound.example' }), 421);
    assert.equal(await as('d.json', { origin: 'https://a.page.example' }), 403); assert.equal(await as('d.json', { origin: 'null' }), 403); assert.equal(await as('d.json', { host: 'localhost:8460', origin: 'http://localhost:3000' }), 403); assert.equal(await as('d.json', { host: 'localhost:8460', origin: 'http://127.0.0.1:8460' }), 403); assert.equal(await as('d.json', { origin: url }), 201);
    assert.deepEqual(told, ['a', 'b', 'c', 'd'].map((n) => `20261230-141502-names files/${n}.json`)); assert.equal(all(runs).length, 4);
    // an address of nothing, written as no client writes it
    for (const bad of ['//', '///', '//[', '/\\', '//?', '//x/runs/20261230-141502-names/files/a.json', 'http://']) assert.equal(await raw(url, `GET ${bad} HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n`), 404, bad);
    assert.equal(await as('e.json', {}), 201);
    // a disk without links: the file is whole under its name all the same, and one of its name stays as it was
    const plain = dir(), other = await listen(collector({ runs: plain, link: () => { throw Object.assign(new Error('no links here'), { code: 'EPERM' }); } })), at = `${other}/runs/20261230-141502-plain/files/a.json`;
    assert.equal((await ask(at, { body: Buffer.from('first') })).status, 201); assert.equal((await ask(at, { body: Buffer.from('second') })).status, 200); assert.deepEqual(all(plain), ['20261230-141502-plain/files/a.json']); assert.equal(fs.readFileSync(path.join(plain, '20261230-141502-plain/files/a.json'), 'utf8'), 'first');
  }
  { // the room it leaves free counts what is being written now
    const runs = dir(), url = await listen(collector({ runs, least: 1000, free: () => 1000 + 3 * 1024 })), u = new URL(url);
    const open = (i) => { const r = http.request({ host: u.hostname, port: u.port, method: 'PUT', path: `/runs/20261230-141502-room/files/f${i}.bin`, headers: { 'content-length': '1024' } }), done = new Promise((go, no) => { r.on('response', (res) => { res.resume(); res.on('end', () => go(res.statusCode)); }); r.on('error', no); }); r.flushHeaders(); return { r, done }; };
    const six = [0, 1, 2, 3, 4, 5].map(open); await new Promise((r) => setTimeout(r, 300)); for (const { r } of six) r.end(Buffer.alloc(1024));
    assert.deepEqual((await Promise.all(six.map((x) => x.done))).sort(), [201, 201, 201, 503, 503, 503]); assert.equal(all(runs).length, 3);
    assert.equal((await ask(`${url}/runs/20261230-141502-room/files/after.bin`, { bytes: 1024 })).status, 201);   // (what was written is no longer counted twice)
  }
  { // a disk that is nearly full: later, and it says so once for each file
    const runs = dir(), said = [], url = await listen(collector({ runs, least: Infinity, say: (s) => said.push(s) })), a = await ask(`${url}/runs/20261230-141502-full/files/a.json`);
    assert.deepEqual([a.status, a.headers['retry-after']], [503, '10']); assert.deepEqual(fs.readdirSync(runs), []);   // (no folder either: nothing is made before it is known to fit)
    assert.equal(said.length, 1); assert.match(said[0], /20261230-141502-full\/files\/a\.json is not kept: the disk is nearly full/);
  }
  { // one file to a place: kept, there already, later, refused
    const runs = dir(), url = await listen(collector({ runs })), at = { run: '20261230-141502-puts', kind: 'files', name: 'a.json' }, bytes = Buffer.from('{}');
    assert.deepEqual(await put({ url, key: null }, at, bytes), { kept: true, there: false }); assert.deepEqual(await put({ url, key: null }, at, bytes), { kept: true, there: true });
    assert.deepEqual(await put({ url, key: null }, { ...at, name: 'A.json' }, bytes), { refused: 404 });
    const full = await listen(collector({ runs: dir(), least: Infinity })); assert.deepEqual(await put({ url: full, key: null }, at, bytes), { later: true, wait: 10, why: '503' });
    const closed = http.createServer(); const gone = await new Promise((go) => closed.listen(0, '127.0.0.1', () => { const u = `http://127.0.0.1:${closed.address().port}`; closed.close(() => go(u)); }));
    const none = await put({ url: gone, key: null }, at, bytes); assert.equal(none.later, true); assert.equal(none.wait, null);
    // the key goes in the request, and what a place answers is read by its status alone
    const seen = [], answers = (status, headers = {}) => async (u, o) => { seen.push([u, o.method, o.headers.authorization, o.redirect]); return new Response('x', { status, headers }); };
    assert.deepEqual(await put({ url: 'https://a.place', key: 'pisco_k' }, at, bytes, { fetch: answers(201) }), { kept: true, there: false }); assert.deepEqual(seen[0], ['https://a.place/runs/20261230-141502-puts/files/a.json', 'PUT', 'Bearer pisco_k', 'manual']);
    assert.deepEqual(await put(here, at, bytes, { fetch: answers(429, { 'retry-after': '60' }) }), { later: true, wait: 60, why: '429' }); assert.equal(seen.at(-1)[2], undefined);
    for (const [status, is] of [[408, { later: true, wait: null, why: '408' }], [500, { later: true, wait: null, why: '500' }], [502, { later: true, wait: null, why: '502' }], [401, { refused: 401 }], [413, { refused: 413 }], [411, { refused: 411 }]]) assert.deepEqual(await put(here, at, bytes, { fetch: answers(status) }), is);
    // a place that sends elsewhere is asked later, and nothing goes to where it points (a network that wants a sign-in first answers so)
    for (const status of [301, 302, 303, 307, 308]) assert.deepEqual(await put(here, at, bytes, { fetch: answers(status, { location: 'https://elsewhere.example/' }) }), { later: true, wait: null, why: 'it sends elsewhere' });
    let reached = 0; const elsewhere = await listen(http.createServer((req, res) => { reached++; req.resume(); res.end('a page to sign in on'); })), pointing = await listen(http.createServer((req, res) => { req.resume(); res.writeHead(307, { location: `${elsewhere}/x` }); res.end(); }));
    assert.deepEqual(await put({ url: pointing, key: 'pisco_k' }, at, bytes), { later: true, wait: null, why: 'it sends elsewhere' }); assert.equal(reached, 0);
    // what no place takes is not sent at all; a place that never answers is given its time and no more
    const never = () => { throw new Error('asked'); };
    assert.deepEqual(await put(here, at, Buffer.alloc(MOST.files + 1), { fetch: never }), { refused: 413 }); assert.deepEqual(await put(here, { ...at, kind: 'samples' }, bytes, { fetch: never }), { refused: 404 });
    const silent = await listen(http.createServer(() => {})); assert.deepEqual(await put({ url: silent, key: null }, at, bytes, { within: 200 }), { later: true, wait: null, why: 'TimeoutError' });
  }
  { // a run's files, in their order, each once: what a place answered is kept beside the run
    const folder = aRun(path.join(dir(), '20261230-141502-order'), { 'files/end.json': '{}', 'files/log.txt.gz': 'l', 'files/gpu.json': '{}', 'files/start.json': '{}', 'samples/000002.json.gz': '2', 'samples/000001.json.gz': '1', 'files/x.part': 'no', 'files/Not.json': 'no', 'samples/000003.json.gz.part': 'no' });
    assert.deepEqual(filesOf(folder).map((f) => `${f.kind}/${f.name}`), ['files/start.json', 'files/gpu.json', 'files/log.txt.gz', 'samples/000001.json.gz', 'samples/000002.json.gz', 'files/end.json']);
    const p = fake(); assert.deepEqual(await sendRun({ folder, places: [here], send: p.send }), [{ place: 'a.place', kept: 6, refused: 0, left: 0 }]);
    assert.deepEqual(p.asked, ['start.json 2', 'gpu.json 2', 'log.txt.gz 1', '000001.json.gz 1', '000002.json.gz 1', 'end.json 2'].map((x, i) => `a.place 20261230-141502-order ${i === 3 || i === 4 ? 'samples' : 'files'}/${x}`));
    const again = fake(); assert.deepEqual(await sendRun({ folder, places: [here], send: again.send }), [{ place: 'a.place', kept: 0, refused: 0, left: 0 }]); assert.deepEqual(again.asked, []);
    aRun(folder, { 'files/shot.png': 'png' }); await sendRun({ folder, places: [here], send: again.send }); assert.deepEqual(again.asked, ['a.place 20261230-141502-order files/shot.png 3']);
    // another place has had none of it
    const other = fake(); assert.equal((await sendRun({ folder, places: [{ ...here, url: 'https://b.place', name: 'b.place' }], send: other.send }))[0].kept, 7);
  }
  { // later, refused, an unknown key, a file too large
    const folder = aRun(path.join(dir(), '20261230-141502-later'), { 'files/start.json': '{}', 'files/big.png': Buffer.alloc(MOST.files + 1), 'files/bad.json': '{}', 'samples/000001.json.gz': '1', 'files/end.json': '{}' }), said = [], slept = [];
    const p = fake((key, n) => (key === 'samples/000001.json.gz' && n === 1 ? { later: true, wait: 7, why: '429' } : key === 'samples/000001.json.gz' && n === 2 ? { later: true, wait: null, why: 'ECONNRESET' } : key === 'files/bad.json' ? { refused: 404 } : { kept: true }));
    const r = await sendRun({ folder, places: [here], send: p.send, say: (s) => said.push(s), sleep: async (ms) => { slept.push(ms); }, patience: 1e9 });
    assert.deepEqual(r, [{ place: 'a.place', kept: 3, refused: 2, left: 0 }]); assert.deepEqual(slept, [7000, 2000]);   // (the wait the place asked for; then its own, which had doubled)
    assert.deepEqual(p.asked.map((a) => a.split(' ')[2]), ['files/start.json', 'files/bad.json', 'samples/000001.json.gz', 'samples/000001.json.gz', 'samples/000001.json.gz', 'files/end.json']);   // (the large one is never sent)
    assert.equal(said.length, 2); assert.match(said[0], /a\.place refused files\/bad\.json \(404\)/); assert.match(said[1], /files\/big\.png is 8388609 bytes, more than a place takes/);
    assert.deepEqual(fs.readFileSync(path.join(folder, 'sent', fs.readdirSync(path.join(folder, 'sent'))[0]), 'utf8').split('\n'), ['kept files/start.json', 'refused 404 files/bad.json', 'refused 413 files/big.png', 'kept samples/000001.json.gz', 'kept files/end.json', '']);
    // a place that does not know the key: nothing more goes there, and nothing is written down, so that all of it goes once the key is known
    const f2 = aRun(path.join(dir(), '20261230-141502-nokey'), { 'files/start.json': '{}', 'files/end.json': '{}' }), q = fake(() => ({ refused: 401 })), lines = [];
    assert.deepEqual(await sendRun({ folder: f2, places: [here], send: q.send, say: (s) => lines.push(s) }), [{ place: 'a.place', kept: 0, refused: 0, left: 2, why: '401' }]); assert.equal(q.asked.length, 1); assert.match(lines[0], /does not know this key/);
    assert.equal((await sendRun({ folder: f2, places: [here], send: fake().send }))[0].kept, 2);
    // a collector asked by a name it does not take as its own (421): the same, for it is of the place and of no file
    const f21 = aRun(path.join(dir(), '20261230-141502-name'), { 'files/start.json': '{}', 'files/end.json': '{}' }), q21 = fake(() => ({ refused: 421 })), l21 = [];
    assert.deepEqual(await sendRun({ folder: f21, places: [here], send: q21.send, say: (s) => l21.push(s) }), [{ place: 'a.place', kept: 0, refused: 0, left: 2, why: '421' }]); assert.equal(q21.asked.length, 1); assert.match(l21[0], /does not take the name it is asked by as its own \(421/);
    assert.equal((await sendRun({ folder: f21, places: [here], send: fake().send }))[0].kept, 2); assert.deepEqual([401, 421, '401', '421', 404, undefined].map(away), [true, true, true, true, false, false]);
    // without patience, what a place puts off stays for the next time
    const f3 = aRun(path.join(dir(), '20261230-141502-left'), { 'files/start.json': '{}', 'files/end.json': '{}' }), off = fake(() => ({ later: true, wait: null, why: 'ETIMEDOUT' }));
    assert.deepEqual(await sendRun({ folder: f3, places: [here], send: off.send }), [{ place: 'a.place', kept: 0, refused: 0, left: 2, why: 'ETIMEDOUT' }]); assert.equal(off.asked.length, 1);
  }
  { // while the app runs: files go as they come, the last one once the run is over and the rest is settled; then patience
    const folder = aRun(path.join(dir(), '20261230-141502-live'), { 'files/start.json': '{}', 'files/end.json': '{}' }); let over = false, t = 0; const p = fake(), steps = [];
    const sleep = async () => { t += 500; steps.push(p.asked.length); if (steps.length === 2) aRun(folder, { 'samples/000001.json.gz': '1' }); if (steps.length === 4) over = true; };
    assert.deepEqual(await sendRun({ folder, places: [here], send: p.send, over: () => over, sleep, now: () => t }), [{ place: 'a.place', kept: 3, refused: 0, left: 0 }]);
    assert.deepEqual(steps, [1, 1, 2, 2]); assert.deepEqual(p.asked.map((a) => a.split(' ')[2]), ['files/start.json', 'samples/000001.json.gz', 'files/end.json']);
    // a place that never answers: the launcher leaves once its patience is over
    const f2 = aRun(path.join(dir(), '20261230-141502-never'), { 'files/start.json': '{}', 'files/end.json': '{}' }), off = fake(() => ({ later: true, wait: null, why: 'ECONNREFUSED' })); let t2 = 0, done = false;
    const r = await sendRun({ folder: f2, places: [here], send: off.send, over: () => done, patience: 5000, sleep: async (ms) => { t2 += ms; if (t2 >= 20_000) done = true; }, now: () => t2 });
    assert.deepEqual(r, [{ place: 'a.place', kept: 0, refused: 0, left: 2, why: 'ECONNREFUSED' }]); assert(t2 >= 20_000 && t2 < 20_000 + 5000 + 60_000, String(t2));
  }
  { // a place that counts the files of a minute is waited out; one that gives no answer is not; a wait is a minute at most
    const files = { 'files/start.json': '{}', 'files/end.json': '{}' }; for (let i = 1; i <= 30; i++) files[`samples/${String(i).padStart(6, '0')}.json.gz`] = '1';
    const folder = aRun(path.join(dir(), '20261230-141502-rate'), files), slept = []; let t = 0, n = 0;
    const counted = fake(() => (++n % 11 === 0 ? { later: true, wait: 60, why: '429' } : { kept: true }));   // (every eleventh asked for is one too many)
    assert.deepEqual(await sendRun({ folder, places: [here], send: counted.send, patience: 150_000, reach: 10_000, sleep: async (ms) => { slept.push(ms); t += ms; }, now: () => t }), [{ place: 'a.place', kept: 32, refused: 0, left: 0 }]); assert.deepEqual(slept, [60_000, 60_000, 60_000]);
    // no answer at all: ten seconds, though the patience is longer
    const f2 = aRun(path.join(dir(), '20261230-141502-reach'), { 'files/start.json': '{}', 'files/end.json': '{}' }), dead = fake(() => ({ later: true, wait: null, why: 'ECONNREFUSED' })); let t2 = 0;
    assert.deepEqual(await sendRun({ folder: f2, places: [here], send: dead.send, patience: 150_000, reach: 10_000, sleep: async (ms) => { t2 += ms; }, now: () => t2 }), [{ place: 'a.place', kept: 0, refused: 0, left: 2, why: 'ECONNREFUSED' }]); assert(t2 > 0 && t2 <= 10_000, String(t2));
    assert.deepEqual(['429', '503', 'ECONNREFUSED', '401', '421', undefined].map(answered), [true, true, false, false, false, false]);
    // a place that takes the request and never answers: the file has no longer than the place is waited for, counted from the
    // start for a run that had ended. Once a place has answered, a file has the time its size needs
    const m1 = aRun(path.join(dir(), '20261230-141502-mute'), { 'files/start.json': '{}', 'files/end.json': '{}' }), mw1 = []; let mt1 = 0;
    assert.deepEqual(await sendRun({ folder: m1, places: [here], patience: 150_000, reach: 10_000, now: () => mt1, sleep: async (ms) => { mt1 += ms; }, send: async (place, at, bytes, o) => { mw1.push(o.within); mt1 += o.within ?? 30_000; return { later: true, wait: null, why: 'TimeoutError' }; } }), [{ place: 'a.place', kept: 0, refused: 0, left: 2, why: 'TimeoutError' }]);
    assert.deepEqual(mw1, [10_000]); assert.equal(mt1, 10_000);
    const m2 = aRun(path.join(dir(), '20261230-141502-once'), { 'files/start.json': '{}', 'files/end.json': '{}' }), mw2 = []; let mt2 = 0;
    await sendRun({ folder: m2, places: [here], patience: 5000, reach: 2000, now: () => mt2, sleep: async (ms) => { mt2 += ms; }, send: async (place, at, bytes, o) => { mw2.push(o.within); return mw2.length === 1 ? { kept: true } : { later: true, wait: null, why: 'TimeoutError' }; } }); assert.deepEqual(mw2.slice(0, 2), [2000, undefined]);
    // (while the run still runs nothing is cut short: its end is not known)
    const m3 = aRun(path.join(dir(), '20261230-141502-runs'), { 'files/start.json': '{}' }), mw3 = []; let mo3 = false;
    await sendRun({ folder: m3, places: [here], over: () => mo3, send: async (place, at, bytes, o) => { mw3.push(o.within); mo3 = true; return { kept: true }; } }); assert.deepEqual(mw3, [undefined]);
    // a place that says an hour is asked again within a minute; its own waits double to a minute and no further; a kept file sets them back
    const f3 = aRun(path.join(dir(), '20261230-141502-waits'), { 'files/start.json': '{}', 'files/a.json': '{}', 'files/end.json': '{}' }), slept3 = [];
    const slow = fake((key, k) => (key === 'files/start.json' && k === 1 ? { later: true, wait: 3600, why: '503' } : key === 'files/a.json' && k <= 8 ? { later: true, wait: null, why: '503' } : key === 'files/end.json' && k === 1 ? { later: true, wait: null, why: '503' } : { kept: true }));
    await sendRun({ folder: f3, places: [here], send: slow.send, patience: 1e9, sleep: async (ms) => { slept3.push(ms); } }); assert.deepEqual(slept3, [60_000, 1000, 2000, 4000, 8000, 16_000, 32_000, 60_000, 60_000, 1000]);
    // start.json first: while the run still runs, what is there before it waits for it
    const f4 = aRun(path.join(dir(), '20261230-141502-first'), { 'files/machine.json': '{}' }), p4 = fake(); let over4 = false, n4 = 0;
    await sendRun({ folder: f4, places: [here], send: p4.send, over: () => over4, sleep: async () => { n4++; if (n4 === 1) assert.deepEqual(p4.asked, []); if (n4 === 2) aRun(f4, { 'files/start.json': '{}' }); if (n4 === 4) { aRun(f4, { 'files/end.json': '{}' }); over4 = true; } } });
    assert.deepEqual(p4.asked.map((a) => a.split(' ')[2]), ['files/start.json', 'files/machine.json', 'files/end.json']);
    // two places: each is sent all of it. And the places a run was started for, which the launcher writes down
    const f5 = aRun(path.join(dir(), '20261230-141502-two'), { 'files/start.json': '{}', 'files/end.json': '{}' }), both = fake(), b = { url: 'https://b.place', name: 'b.place', key: null };
    assert.deepEqual((await sendRun({ folder: f5, places: [here, b], send: both.send })).map((s) => [s.place, s.kept]), [['a.place', 2], ['b.place', 2]]);
    assert.equal(meantOf(f5, [here, b]), null); meantFor(f5, [b]); assert.deepEqual(meantOf(f5, [here, b]), [b]); meantFor(f5, []); assert.deepEqual(meantOf(f5, [here, b]), []); assert.deepEqual(filesOf(f5).length, 2);
  }
  { // a run made by hand has a name from when it began, the same each time; the places of a file; a key only where it is safe
    const folder = aRun(path.join(dir(), 'by-hand')), name = nameOf(folder); assert.match(name, /^20261230-141502-[a-z0-9]{6}$/); assert.equal(nameOf(folder), name); assert.equal(nameOf(path.join(top, '20261230-141502-order')), '20261230-141502-order');
    fs.mkdirSync(path.join(path.dirname(folder), 'no-run')); aRun(path.join(path.dirname(folder), 'another-thing'), { 'files/start.json': '{"format":"another thing"}' });   // (a folder is a run by what its start says)
    assert.deepEqual(runsIn(path.dirname(folder)), [folder]); assert.deepEqual(runsIn(path.join(top, 'none')), []);
    const d = dir(); fs.writeFileSync(path.join(d, 'key'), ' pisco_secret\n'); fs.writeFileSync(path.join(d, 'empty'), '\n');
    fs.writeFileSync(path.join(d, 'debug.json'), JSON.stringify({ to: [{ url: 'https://a.place/' }, { url: 'https://b.place', key: 'key' }, { url: 'http://127.0.0.1:8460' }] }));
    assert.deepEqual(placesOf(path.join(d, 'debug.json')), [{ url: 'https://a.place', name: 'a.place', key: null }, { url: 'https://b.place', name: 'b.place', key: 'pisco_secret' }, { url: 'http://127.0.0.1:8460', name: '127.0.0.1:8460', key: null }]);
    assert.throws(() => placeAt('http://a.place', path.join(d, 'key')), /a place is https/); assert.throws(() => placeAt('ftp://127.0.0.1'), /a place is https/); assert.throws(() => placeAt('https://a.place', path.join(d, 'empty')), /a\.place: no key in the file of its key/);
    assert.equal(placeAt('http://localhost:1').name, 'localhost:1'); assert.equal(placeAt('http://[::1]:2').name, '[::1]:2'); assert.equal(placeAt('https://a.place/base/').url, 'https://a.place/base');
    // a place is an address alone; what is wrong with a key's file is said without what "key" holds (somebody may paste the key there)
    for (const bad of ['https://a.place/?x=1', 'https://a.place/#x', 'https://you@example.org/', 'not an address']) assert.throws(() => placeAt(bad), /a place is an address/, bad);
    assert.throws(() => placeAt('https://a.place', path.join(d, 'pisco_pasted')), (e) => /a\.place: the file of its key cannot be read \(ENOENT\)/.test(e.message) && !e.message.includes('pisco_pasted'));
    for (const [text, says] of [['{"to": "https://a.place"}', /bad\.json: a places file is/], ['{"to": ["https://a.place"]}', /a places file is/], ['{"places": []}', /a places file is/], ['{"to": [{"url": "https://a.place", "key": pisco_pasted}]}', /a places file is/], ['{"to": [{"url": "http://a.place"}]}', /bad\.json: .*a place is https/]]) {
      fs.writeFileSync(path.join(d, 'bad.json'), text); assert.throws(() => placesOf(path.join(d, 'bad.json')), (e) => says.test(e.message) && !e.message.includes('pisco_pasted'), text);
    }
    assert.throws(() => placesOf(path.join(d, 'none.json')), /none\.json: it cannot be read \(ENOENT\)/);
  }
  { // what a program printed: whole lines, each with its time, and of a very long log its start and its end
    let t = 0; const log = new Log(() => t); log.write(1, Buffer.from('one\r\ntw')); t = 5; log.write(2, Buffer.from('err\n')); log.write(1, Buffer.from([0x6f, 0x20, 0xc3])); t = 9; log.write(1, Buffer.from([0xa9, 0x0a, 0x65, 0x6e, 0x64])); log.end();
    assert.deepEqual([...log.head, ...log.tail], [[0, 1, 'one'], [5, 2, 'err'], [9, 1, 'two é'], [9, 1, 'end']]); assert.equal(log.text(-1), '1\t1\tone\n6\t2\terr\n10\t1\ttwo é\n10\t1\tend\n'); assert.deepEqual(log.last(2), ['two é', 'end']);
    const long = new Log(() => 0), line = 'x'.repeat(1 << 20); for (let i = 0; i < 40; i++) long.line(1, `${i} ${line}`);
    assert.equal(long.lines, 40); assert(long.left > 20 && long.left < 30); assert.equal(long.head[0][2].split(' ')[0], '0'); assert.equal(long.tail.at(-1)[2].split(' ')[0], '39'); assert.match(long.text(0), /\n\t\t\(\d+ lines left out\)\n/);
    // once a line went to the end, all do: the lines stay in their order
    const mixed = new Log(() => 0), big = 'x'.repeat(3 << 20); mixed.line(1, `A ${big}`); mixed.line(1, `B ${big}`); mixed.line(1, 'C'); mixed.line(1, 'D');
    assert.deepEqual([...mixed.head, ...mixed.tail].map((l) => l[2][0]), ['A', 'B', 'C', 'D']); assert.deepEqual(mixed.last(2), ['C', 'D']); assert.equal(mixed.head.length, 1);
    // a program that never ends its line: it is cut into lines
    const endless = new Log(() => 0); endless.write(1, Buffer.alloc(200_000, 0x61)); assert.equal(endless.lines, 3); endless.end(); assert.equal(endless.lines, 4); assert(endless.head.every((l) => l[2].length <= 65536));
    for (const own of ['log.txt.gz=x', 'start.json=x', 'machine.json=x', 'trace.part=x']) assert.throws(() => added(own), /--add/, own);
    assert.throws(() => marked('Begin=x'), /--mark/); assert.throws(() => added('end.json=x'), /--add/); assert.throws(() => added('a/b.json=x'), /--add/); assert.deepEqual(added('report.json=a=b'), { name: 'report.json', from: 'a=b' });
  }
  { // the launcher with a program of this computer: its log, its marks, its end, what is added, and all of it at the collector
    const runs = dir(), url = await listen(collector({ runs })), d = dir(), folder = path.join(d, 'runs', '20261230-141502-launch'), reports = path.join(d, 'reports'); fs.mkdirSync(reports);
    fs.writeFileSync(path.join(reports, 'old.json'), '{"old":1}'); fs.utimesSync(path.join(reports, 'old.json'), 1, 1);
    fs.writeFileSync(path.join(d, 'prog.mjs'), `import fs from 'node:fs'; console.log('loading /Users/somebody/game'); console.log('flight begins'); await new Promise((r) => setTimeout(r, 150)); console.error('flight ends'); fs.writeFileSync(${JSON.stringify(path.join(reports, 'new.json'))}, '{"fps":60}'); console.log('flight begins'); process.exit(3);`);
    const out = { text: '', write(b) { this.text += b; } }, said = [], made = { facts: async () => ({ power: { source: 'battery', percent: 50 } }), powered: async () => ({ source: 'ac', percent: 51 }) };   // (the machine, made up: the test is of no computer's own)
    const r = await launch({ command: [process.execPath, path.join(d, 'prog.mjs'), '/Users/somebody/x'], folder, outside: true, tags: 'host=outside', note: 'a try', marks: [marked('begin=^flight begins'), marked('end=flight ends')], add: [added(`report.json=${reports}`), added(`none.json=${path.join(d, 'none')}`)], places: [placeAt(url)], say: (s) => said.push(s), out, err: out, ...made });
    assert.equal(r.code, 3); assert.deepEqual(r.sent, [{ place: new URL(url).host, kept: 5, refused: 0, left: 0 }]); assert.equal(r.lingering, null);
    assert.deepEqual(all(path.join(runs, '20261230-141502-launch')), ['files/end.json', 'files/log.txt.gz', 'files/machine.json', 'files/report.json', 'files/start.json']);
    const run = readRun(path.join(runs, '20261230-141502-launch')), { start, end } = run, logText = zlib.gunzipSync(fs.readFileSync(path.join(runs, '20261230-141502-launch/files/log.txt.gz'))).toString();
    assert.equal(start.outside, true); assert.deepEqual(start.tags, { host: 'outside' }); assert.equal(start.app.name, path.basename(process.execPath, path.extname(process.execPath))); assert(!JSON.stringify(start).includes('somebody')); assert(!logText.includes('somebody')); assert(!JSON.stringify(end).includes('somebody'));
    assert.deepEqual([end.code, end.signal, end.note, end.added, end.log], [3, null, 'a try', ['report.json'], { lines: 4, left_out: 0 }]); assert.deepEqual(end.marks.map((m) => m.name), ['begin', 'end', 'begin']);
    // (times are ms since the run began, in their order; a mark's is when the launcher heard the line)
    const times = logText.split('\n').slice(0, -1).map((l) => Number(l.split('\t')[0])); assert(end.marks[1].at >= end.marks[0].at && end.marks[2].at >= end.marks[1].at); for (const t of [...times, ...end.marks.map((m) => m.at)]) assert(t >= 0 && t < 20_000, String(t)); assert(end.seconds >= 0.1 && end.seconds < 20, String(end.seconds));
    assert(out.text.includes('flight begins') && out.text.includes('flight ends'));   // (what the app prints is shown as it comes)
    assert.deepEqual(run.machine, { power: { source: 'battery', percent: 50 } }); assert.deepEqual(end.power, { source: 'ac', percent: 51 }); assert.equal(fs.readFileSync(path.join(folder, 'sent', 'places.txt'), 'utf8'), `${url}\n`);
    assert.deepEqual(end.last, ['loading /Users/~/game', 'flight begins', 'flight ends', 'flight begins']); assert.deepEqual(logText.split('\n').map((l) => l.split('\t').slice(1).join(' ')), ['1 loading /Users/~/game', '1 flight begins', '2 flight ends', '1 flight begins', '']);
    assert.equal(fs.readFileSync(path.join(runs, '20261230-141502-launch/files/report.json'), 'utf8'), '{"fps":60}'); assert(said.some((s) => /none\.json is not added/.test(s))); assert(said.some((s) => /5 files kept/.test(s)));
    // what is read of it
    const lines = saidOf(folder); assert.match(lines[0], /host=outside {2}a program of the computer's own {2}\S+ {2}on its battery/); assert.match(lines.at(-1), /ended with 3 after [\d.]+ s; marks: begin [\d.]+ s, end [\d.]+ s, begin [\d.]+ s; at its end on power$/);
    const part = between(run, { fromMark: 'begin', toMark: 'end' }); assert(part.to > part.from); assert.deepEqual(between(run, {}), {}); assert.throws(() => between(run, { fromMark: 'none' }), /no mark "none" \(its marks: begin, end\)/);
    assert.equal(between(run, { fromMark: 'end', toMark: 'begin' }).to, end.marks[2].at / 1000);   // (the first of the other after it)
    // a program that is not there: said, and the run says so too
    const f2 = path.join(d, 'runs', '20261230-141502-absent'), r2 = await launch({ command: [path.join(d, 'no-such-program')], folder: f2, outside: true, say: (s) => said.push(s), out, err: out });
    assert.equal(r2.code, 127); assert.match(readRun(f2).end.failed, /ENOENT/); assert(said.some((s) => /did not start/.test(s)));
    // tags that are none: nothing is started
    await assert.rejects(launch({ command: ['x'], folder: path.join(d, 'bad'), tags: 'Bad' }), /"Bad" is not <name>=<value>/); assert(!fs.existsSync(path.join(d, 'bad')));
    // what is added is a file of this run: an old one in the folder is not, nor what a link there names; a path that is a file is taken as it is
    const olds = path.join(d, 'olds'), quiet = { say: () => {}, out, err: out, ...made }; fs.mkdirSync(olds); fs.writeFileSync(path.join(olds, 'old.json'), '{}'); fs.utimesSync(path.join(olds, 'old.json'), 1, 1); fs.symlinkSync(path.join(d, 'prog.mjs'), path.join(olds, 'link.json')); fs.writeFileSync(path.join(d, 'plain.txt'), 'plain');
    const f3 = path.join(d, 'runs', '20261230-141502-adds'), said3 = [], r3 = await launch({ command: [process.execPath, '-e', 'for (let i = 0; i < 30; i++) console.log("line", i)'], folder: f3, outside: true, add: [added(`old.json=${olds}`), added(`plain.txt=${path.join(d, 'plain.txt')}`)], ...quiet, say: (s) => said3.push(s) });
    const end3 = readRun(f3).end; assert.equal(r3.code, 0); assert.deepEqual(end3.added, ['plain.txt']); assert(said3.some((s) => /old\.json is not added: .*no file of this run in it/.test(s)), said3.join('\n')); assert.equal(end3.log.lines, 30); assert(!('last' in end3));   // (and the last lines are a failing run's alone)
    await assert.rejects(launch({ command: ['x'], folder: path.join(d, 'twice'), outside: true, add: [added('a.json=x'), added('a.json=y')] }), /two files of one name/); assert(!fs.existsSync(path.join(d, 'twice')));
    // a failing program: its last 20 lines, none longer than a screen. One a signal ended: which
    const f4 = path.join(d, 'runs', '20261230-141502-fails'); await launch({ command: [process.execPath, '-e', 'for (let i = 0; i < 30; i++) console.log(i, "x".repeat(i === 29 ? 5000 : 3)); process.exit(1)'], folder: f4, outside: true, ...quiet });
    const end4 = readRun(f4).end; assert.equal(end4.last.length, 20); assert.equal(end4.last[0], '10 xxx'); assert.match(end4.last.at(-1), /^29 x{1997} \(3003 more\)$/);
    const f5 = path.join(d, 'runs', '20261230-141502-killed'), r5 = await launch({ command: [process.execPath, '-e', 'console.log("up"); process.kill(process.pid, "SIGKILL")'], folder: f5, outside: true, ...quiet });
    assert.deepEqual([r5.code, r5.signal], [null, 'SIGKILL']); assert.equal(readRun(f5).end.signal, 'SIGKILL'); assert.match(saidOf(f5).at(-1), /ended by SIGKILL after/);
    // an app of pisco's: started through the host, with the run's folder and its tags; the run's clock is its recorder's
    const hostFile = path.join(d, 'host.mjs'), env = { ...process.env }; for (const k of ['SW_GPU', 'SW_DEBUG_RUN', 'SW_DEBUG_TAGS']) delete env[k];
    fs.writeFileSync(hostFile, `import fs from 'node:fs'; import path from 'node:path'; fs.writeFileSync(path.join(process.env.SW_DEBUG_RUN, 'files', 'start.json'), JSON.stringify({ format: 'pisco-debug-run', version: 1, began: new Date(Date.now() - 60_000).toISOString(), tags: {}, app: { name: 'made up' }, computer: { system: 'x' } })); console.log(JSON.stringify([process.env.SW_DEBUG_TAGS, process.env.SW_GPU, process.argv.slice(2)]));`);
    const f6 = path.join(d, 'runs', '20261230-141502-app'), r6 = await launch({ command: ['an.image', '--flag'], folder: f6, tags: 'rays=1', host: hostFile, env, ...quiet }), run6 = readRun(f6);
    assert.equal(r6.code, 0); assert.deepEqual(JSON.parse(zlib.gunzipSync(fs.readFileSync(path.join(f6, 'files/log.txt.gz'))).toString().split('\t')[2]), ['rays=1', 'native', ['an.image', '--flag']]);
    assert.equal(run6.start.app.name, 'made up'); assert(run6.end.seconds >= 60 && run6.end.seconds < 80, String(run6.end.seconds));
    // the host itself, with an app that is not there: the start is the launcher's, and what the host said is the run's last lines
    const f7 = path.join(d, 'runs', '20261230-141502-no-app'), r7 = await launch({ command: [path.join(d, 'absent.wasm'), 'x.exe'], folder: f7, tags: 'try=1', env, ...quiet }), run7 = readRun(f7);
    assert.notEqual(r7.code, 0); assert.equal(run7.start.launcher, true); assert(!('outside' in run7.start)); assert.deepEqual(run7.start.tags, { try: '1' }); assert.equal(run7.start.app.name, 'absent'); assert(run7.end.last.some((l) => l.includes('run-node.mjs')), run7.end.last.join('\n'));
    // a program the app left behind holds its output open: the run has its end at the app's own, and is not kept waiting; what the
    // other prints later is still read (it is not ended for printing to nobody), until it ends
    if (process.platform !== 'win32') {
      const f8 = path.join(d, 'runs', '20261230-141502-helper'), done = path.join(d, 'done'), o8 = { text: '', write(b) { this.text += b; } }, t8 = Date.now(); let seen = null;
      const r8 = await launch({ command: ['/bin/sh', '-c', `(sleep 4; echo late; touch '${done}') & echo started`], folder: f8, outside: true, ...quiet, out: o8, err: o8, written: (f) => { seen = fs.existsSync(path.join(f, 'files/end.json')); } }), end8 = readRun(f8).end;
      assert.equal(r8.code, 0); assert(Date.now() - t8 < 3900, String(Date.now() - t8)); assert.deepEqual(end8.log, { lines: 1, left_out: 0 }); assert(end8.seconds < 1.5, String(end8.seconds)); assert.equal(seen, true);
      assert(r8.lingering instanceof Promise); assert(!fs.existsSync(done)); await r8.lingering; assert(fs.existsSync(done)); assert.match(o8.text, /started\nlate\n/);
    }
    // a place that gives no answer is not waited for longer than `reach`, though the patience is long
    { const f9 = path.join(d, 'runs', '20261230-141502-dead'), t9 = Date.now(), r9 = await launch({ command: [process.execPath, '-e', '0'], folder: f9, outside: true, places: [placeAt('http://127.0.0.1:1')], patience: 60_000, reach: 300, ...quiet });
      assert.equal(r9.code, 0); assert.equal(r9.sent[0].kept, 0); assert(r9.sent[0].left >= 3, JSON.stringify(r9.sent)); assert(!answered(r9.sent[0].why)); assert(Date.now() - t9 < 8000, String(Date.now() - t9)); }
    // a signal: at a terminal a Ctrl-C reached the app on its own, and it is not given a second one; elsewhere it is passed on. SIGTERM always is
    if (process.platform !== 'win32') for (const terminal of [true, false]) {
      const f10 = path.join(d, 'runs', `20261230-141502-term${terminal ? 1 : 0}`), o10 = { text: '', write(b) { this.text += b; } };
      const going = launch({ command: [process.execPath, '-e', 'process.on("SIGINT", () => console.log("one more")); console.log("up"); setTimeout(() => {}, 30_000)'], folder: f10, outside: true, terminal, ...quiet, out: o10, err: o10 });
      await until(() => o10.text.includes('up')); process.kill(process.pid, 'SIGINT'); await (terminal ? new Promise((go) => setTimeout(go, 400)) : until(() => o10.text.includes('one more'))); process.kill(process.pid, 'SIGTERM');
      const r10 = await going; assert.equal(r10.signal, 'SIGTERM'); assert.equal(o10.text.includes('one more'), !terminal);
    }
  }
  { // the command line, as a person types it
    const home = dir(), runsA = dir(), a = await listen(collector({ runs: runsA })), runsB = dir(), b = await listen(collector({ runs: runsB })), env = { PISCO_HOME: home }, d = dir(), mine = path.join(home, 'debug-runs');
    fs.writeFileSync(path.join(d, 'prog.mjs'), `console.log('flight begins'); console.error('to its errors'); process.exit(3);`);
    const one = await run(cliFile, ['run', '--outside', '--to', a, '--tag', 'try=1', '--mark', 'begin=^flight', process.execPath, path.join(d, 'prog.mjs')], { env });
    assert.equal(one.code, 3, one.err); assert.equal(one.out, 'flight begins\n'); assert.match(one.err, /to its errors\n/); assert.match(one.err, /4 files kept/); assert.match(one.err, /try=1 {2}a program of the computer's own/); assert.match(one.err, /ended with 3 after [\d.]+ s; marks: begin/); assert.match(one.err, /the run is in /);
    const [first] = fs.readdirSync(runsA); assert.deepEqual(fs.readdirSync(mine), [first]); assert.deepEqual(all(path.join(runsA, first)), ['files/end.json', 'files/log.txt.gz', 'files/machine.json', 'files/start.json']);
    // a run goes to the places it was started for: a later one, started for another place, takes none of it there
    fs.writeFileSync(path.join(home, 'debug.json'), JSON.stringify({ to: [{ url: b }] }));
    const two = await run(cliFile, ['run', '--outside', process.execPath, '-e', 'setTimeout(() => {}, 400)'], { env }); assert.equal(two.code, 0, two.err);
    assert.equal(fs.readdirSync(mine).length, 2); assert.deepEqual(fs.readdirSync(runsB), fs.readdirSync(mine).filter((n) => n !== first)); assert.deepEqual(fs.readdirSync(runsA), [first]);
    // send: nothing left to send; a folder that is no run; a run made by hand, to a place named here; an option after the folders
    const none = await run(cliFile, ['send'], { env }); assert.equal(none.code, 0, none.err); assert.match(none.err, /nothing to send \(2 runs/);
    const absent = await run(cliFile, ['send', path.join(d, '20261230-141502-absent')], { env }); assert.equal(absent.code, 2); assert.match(absent.err, /no debug run/);
    const hand = aRun(path.join(d, 'by-hand')), sent = await run(cliFile, ['send', '--to', a, hand], { env }); assert.equal(sent.code, 0, sent.err); assert.match(sent.err, /1 files kept/); assert.match(sent.err, /all of it is sent/); assert.equal(fs.readdirSync(runsA).length, 2);
    const after = await run(cliFile, ['send', hand, '--to', a], { env }); assert.equal(after.code, 2); assert.match(after.err, /--to comes before the folders/);
    // without a folder, a run that nobody started for a place is not sent, and that is said
    { const runsH = dir(); aRun(path.join(runsH, '20261230-141502-hand')); const r = await run(cliFile, ['send', '--to', a, '--runs', runsH], { env });
      assert.equal(r.code, 0, r.err); assert.match(r.err, /1 runs were started for no place and are not sent: node tools\/debug\.mjs send <its folder>/); assert.match(r.err, /nothing to send \(0 runs/); assert(!fs.readdirSync(runsA).includes('20261230-141502-hand')); }
    // somebody whose name is a word of the run's own: the format, the tags and the marks stay what they are; what the app was given does not say the name
    { const h = path.join(dir(), 'pisco'); fs.mkdirSync(h); const before = new Set(fs.readdirSync(mine));
      const r = await run(cliFile, ['run', '--outside', '--tag', 'made-by=pisco', '--mark', 'pisco=^up', '--note', `of ${h}`, process.execPath, '-e', 'console.log("up")', path.join(h, 'a file')], { env: { ...env, HOME: h, USERPROFILE: h } });
      const [name] = fs.readdirSync(mine).filter((n) => !before.has(n)), got = readRun(path.join(mine, name)); assert.equal(r.code, 0, r.err); assert.match(r.err, /made-by=pisco/);
      assert.equal(got.start.format, 'pisco-debug-run'); assert.deepEqual(got.start.tags, { 'made-by': 'pisco' }); assert.deepEqual(got.end.marks.map((m) => m.name), ['pisco']); assert(!JSON.stringify(got.start.args).includes('pisco')); assert(!got.end.note.includes('pisco')); assert.deepEqual(Object.keys(got.start).sort(), ['app', 'args', 'began', 'computer', 'format', 'launcher', 'outside', 'settings', 'tags', 'version']); }
    // what is wrong is said in a line, and nothing is started
    for (const [args, says] of [[['run', '--nope', 'x'], /no option --nope/], [['run', '--outside', '--tag', 'Bad=1', 'x'], /--tag: "Bad=1" is not <name>=<value>/], [['collect', '--port', 'abc'], /--port abc/], [['collect', '--port', '99999'], /--port 99999/], [['fly'], /node tools\/debug\.mjs run/], [['run'], /node tools\/debug\.mjs run/], [['run', '--to', 'not an address', 'x'], /a place is an address/], [['run', '--add', 'trace.part=x', 'x'], /--add/]]) {
      const r = await run(cliFile, args, { env }); assert.equal(r.code, 2, args.join(' ')); assert.match(r.err, says); assert(!/\n\s+at /.test(r.err), r.err); assert(!r.err.includes('is kept in'), r.err);
    }
    assert.equal(fs.readdirSync(mine).length, 3);   // (nothing more than the three runs above)
    // a places file that is none: said with its name, and with nothing of what it holds. The usage is still there
    fs.writeFileSync(path.join(home, 'debug.json'), '{"to": [{"url": "https://a.place", "key": pisco_pasted}]}'); const bad = await run(cliFile, ['send'], { env }); assert.equal(bad.code, 2); assert.match(bad.err, /debug\.json: a places file is/); assert(!bad.err.includes('pisco_pasted'));
    assert.match((await run(cliFile, [], { env })).err, /node tools\/debug\.mjs run/); fs.rmSync(path.join(home, 'debug.json'));
    // a signal is the app's: sent to the launcher alone it is passed on, and the run has its end
    if (process.platform !== 'win32') for (const signal of ['SIGTERM', 'SIGINT', 'SIGHUP']) {
      const before = new Set(fs.readdirSync(mine)); let sent1 = false;
      const r = await run(cliFile, ['run', '--outside', process.execPath, '-e', 'console.log("up"); setTimeout(() => {}, 30_000)'], { env, during: (c, out) => { if (!sent1 && out.includes('up')) { sent1 = true; c.kill(signal); } } });
      const [name] = fs.readdirSync(mine).filter((n) => !before.has(n)), end = readRun(path.join(mine, name)).end; assert.equal(r.code, 1, r.err); assert.equal(end.signal, signal); assert.match(r.err, new RegExp(`ended by ${signal} after`)); assert.match(r.err, /no place to send to/);
    }
    // whoever reads what the app prints goes away: the run still has its log and its end
    { const before = new Set(fs.readdirSync(mine)); let cut = false;
      await run(cliFile, ['run', '--outside', process.execPath, '-e', 'let n = 0; const t = setInterval(() => { console.log("line", n++); if (n === 200) clearInterval(t); }, 2)'], { env, during: (c, out) => { if (!cut && out.includes('line 3')) { cut = true; c.stdout.destroy(); c.stderr.destroy(); } } });
      const [name] = fs.readdirSync(mine).filter((n) => !before.has(n)), end = readRun(path.join(mine, name)).end; assert.deepEqual([end.code, end.log.lines], [0, 200]); assert(all(path.join(mine, name)).includes('files/log.txt.gz')); }
    // collect: ready; takes a run and says what the run said when its end comes; passes it on, but not to itself
    { const runsC = dir(), port = await new Promise((go) => { const s = net.createServer().listen(0, '127.0.0.1', () => { const n = s.address().port; s.close(() => go(n)); }); }), url = `http://127.0.0.1:${port}`; let child = null, err = '';
      const ended = run(cliFile, ['collect', '--port', String(port), '--runs', runsC, '--to', url, '--to', b], { env: { ...env, PISCO_DEBUG_PASS_MS: '100' }, during: (c, o, e) => { child = c; err = e; } });
      await until(() => err.includes('passed on to')); assert.match(err, new RegExp(`what comes is passed on to ${new URL(b).host}\n`)); assert.equal(await (await fetch(url)).text(), 'pisco debug collector: ready\n');
      const whole = aRun(path.join(d, '20261230-141502-pass'), { 'files/start.json': JSON.stringify({ format: 'pisco-debug-run', version: 1, began: '2026-12-30T14:15:02.000Z', tags: { from: 'elsewhere' }, app: { name: 'an app' }, outside: true, computer: { system: 'darwin' } }), 'files/end.json': JSON.stringify({ ended: '2026-12-30T14:15:03.000Z', code: 0, signal: null, seconds: 1, marks: [], log: { lines: 0, left_out: 0 }, added: [] }) });
      assert.deepEqual(await sendRun({ folder: whole, places: [placeAt(url)] }), [{ place: `127.0.0.1:${port}`, kept: 2, refused: 0, left: 0 }]);
      await until(() => fs.existsSync(path.join(runsB, '20261230-141502-pass', 'files', 'end.json')) && /2 files kept {2}20261230-141502-pass/.test(err)); assert.match(err, /from=elsewhere {2}a program of the computer's own/); assert.match(err, /ended with 0 after 1\.0 s/);
      // a run that cannot be read: what is said of it is plain text too, whatever the run holds
      const odd = aRun(path.join(d, '20261230-141502-odd'), { 'files/start.json': JSON.stringify({ format: 'pisco-debug-run', version: '\x1b[2J' }), 'files/end.json': '{}' }); await sendRun({ folder: odd, places: [placeAt(url)] });
      await until(() => /a run of version \?\[2J/.test(err)); assert(!err.includes('\x1b'));
      child.kill(); await ended; }
    { const odd = aRun(path.join(d, '20261230-141502-esc'), { 'files/start.json': JSON.stringify({ format: 'pisco-debug-run', version: '\x1b]0;a title\x07' }) }), r = await run(readerFile, [odd]); assert.equal(r.code, 1); assert.match(r.err, /a run of version \?\]0;a title\?: this reads version 1/); assert(!r.err.includes('\x1b') && !r.err.includes('\x07'), JSON.stringify(r.err)); }
  }
  { // what is read: the part the marks name, a part with nothing in it, a run cut short, and nothing that moves a terminal
    const sample = (from, more = {}) => zlib.gzipSync(JSON.stringify({ frames: { from, each: Array(50).fill(1000) }, total: { errors: { count: 0 }, pipelines: { made: 0, waits: 0, longest: 0 } }, memory: { process: 2 ** 30 }, ...more }));   // (50 frames of 10 ms)
    const start = JSON.stringify({ format: 'pisco-debug-run', version: 1, began: '2026-12-30T14:15:02.000Z', tags: { try: '1' }, app: { name: 'an \x1b]0;app\x07' }, computer: { system: 'darwin' } });
    const end = (marks) => JSON.stringify({ ended: '2026-12-30T14:15:04.000Z', code: 0, signal: null, seconds: 2, marks, log: { lines: 0, left_out: 0 }, added: [] });
    const f = aRun(path.join(dir(), '20261230-141502-read'), { 'files/start.json': start, 'samples/000001.json.gz': sample(0), 'samples/000002.json.gz': sample(500, { last: true }), 'files/end.json': end([{ name: 'lap', at: 200 }, { name: 'turn', at: 400 }, { name: 'lap', at: 700 }]) });
    const whole = saidOf(f); assert.match(whole[1], /frames 100 in 1\.0 s: 100\.0 a second/); assert(!whole[0].includes('cut short')); assert(!/[\x00-\x1f\x7f]/.test(whole.join('')));
    assert.match(saidOf(f, { fromMark: 'lap', toMark: 'turn' })[1], /frames 20 in 0\.2 s/); assert.match(saidOf(f, { fromMark: 'lap', toMark: 'lap' })[1], /frames 50 in 0\.5 s/);   // (from a mark to the next time it came)
    const often = aRun(path.join(dir(), '20261230-141502-often'), { 'files/start.json': start, 'files/end.json': end([{ name: 'a', at: 100 }, { name: 'tick', at: 200 }, { name: 'tick', at: 300 }, { name: 'a', at: 350 }, { name: 'tick', at: 400 }, { name: 'tick', at: 1500 }]) });
    assert.match(saidOf(often).at(-1), /; marks: a 0\.1 s, tick 0\.2 s to 1\.5 s \(4 times\), a 0\.3 s$/);   // (the name a line of every frame has is said once)
    assert.match(saidOf(f, { toMark: 'turn', last: 0.1 })[1], /frames 10 in 0\.1 s/); assert.match(saidOf(f, { from: 5 })[1], /frames none in the part asked for \(the run has 100, to 1\.0 s\)/);
    // its recorder did not end (no last sample): up to its last ten seconds are not there, and it says so. With no sample at all its end says how it ended
    const cut = aRun(path.join(dir(), '20261230-141502-cut'), { 'files/start.json': start, 'samples/000001.json.gz': sample(0), 'files/end.json': end([]) }), early = aRun(path.join(dir(), '20261230-141502-early'), { 'files/start.json': start, 'files/end.json': end([]) }), going = aRun(path.join(dir(), '20261230-141502-going'), { 'files/start.json': start });
    assert(saidOf(cut)[0].endsWith('(cut short)')); assert(!saidOf(early)[0].includes('cut short')); assert(saidOf(going)[0].endsWith('(cut short)'));
    // a sample that unpacks to more than any recorder writes is not read
    const bomb = aRun(path.join(dir(), '20261230-141502-bomb'), { 'files/start.json': start, 'samples/000001.json.gz': zlib.gzipSync(Buffer.alloc(65 << 20, 0x20)) }); assert.throws(() => readRun(bomb), /its samples unpack to more than 67108864 bytes: not read$/);
    // and a collector, which reads in its own process what anybody sent it, reads no run whose samples unpack to more than it is given for all of them
    const many = Object.fromEntries([1, 2, 3].map((i) => [`samples/00000${i}.json.gz`, zlib.gzipSync(JSON.stringify({ frames: { from: 0, each: Array(20_000).fill(1000) }, total: { errors: { count: 0 }, pipelines: { made: 0, waits: 0, longest: 0 } }, memory: { process: 1 } }))]));
    const heavy = aRun(path.join(dir(), '20261230-141502-heavy'), { 'files/start.json': start, ...many }); assert.equal(readRun(heavy).samples.length, 3); assert.equal(readRun(heavy, { most: 400_000 }).samples.length, 3);
    assert.throws(() => saidOf(heavy, {}, { most: 250_000 }), /its samples unpack to more than 250000 bytes: not read here \(node tools\/debug-run\.mjs .*20261230-141502-heavy reads it\)/);
    // the reader's own command line
    const cli = await run(readerFile, ['--from-mark', 'lap', '--to-mark', 'turn', f]); assert.equal(cli.code, 0, cli.err); assert.match(cli.out, /frames 20 in 0\.2 s/);
    for (const args of [['--help'], ['--nope', f], ['--from', '1', '--from-mark', 'lap', f], ['--to', '1', '--to-mark', 'lap', f], ['--last', '1', '--from', '1', f], ['--from', 'soon', f]]) assert.equal((await run(readerFile, args)).code, 2, args.join(' '));
    const no = await run(readerFile, ['--from-mark', 'none', f]); assert.equal(no.code, 1); assert.match(no.err, /no mark "none"/);
  }
  { // the computer's power, as its own tools say it
    const mac = (text) => power('darwin', async () => text);
    assert.deepEqual(await mac("Now drawing from 'AC Power'\n -InternalBattery-0 (id=1)\t89%; charged; 0:00 remaining present: true\n"), { source: 'ac', percent: 89 });
    assert.deepEqual(await mac("Now drawing from 'Battery Power'\n -InternalBattery-0 (id=1)\t41%; discharging; 3:10 remaining present: true\n"), { source: 'battery', percent: 41 }); assert.equal(await mac(null), null);
    assert.deepEqual(await mac("Now drawing from 'AC Power'\n"), { source: 'ac', percent: null });   // (a Mac without a battery)
    const win = (text) => power('win32', async () => text); assert.deepEqual(await win('2 100\r\n'), { source: 'ac', percent: 100 }); assert.deepEqual(await win('1 57\r\n'), { source: 'battery', percent: 57 }); assert.deepEqual(await win(''), { source: 'ac', percent: null }); assert.equal(await win(null), null);
    for (const [status, source] of [[3, 'ac'], [6, 'ac'], [9, 'ac'], [4, 'battery'], [5, 'battery']]) assert.equal((await win(`${status} 40\r\n`)).source, source, String(status));   // (charging, full: on its charger; low, critical: not)
    assert.equal(await power('sunos'), null);
    // a Linux, by what it lists: a mouse's battery is not the computer's
    const sys = dir(), supply = (name, files) => { fs.mkdirSync(path.join(sys, name), { recursive: true }); for (const [k, v] of Object.entries(files)) fs.writeFileSync(path.join(sys, name, k), `${v}\n`); }, linux = () => power('linux', undefined, sys);
    assert.equal(await power('linux', undefined, path.join(sys, 'none')), null); supply('hidpp_battery_0', { type: 'Battery', scope: 'Device', status: 'Discharging', capacity: 40 }); supply('AC', { type: 'Mains', online: 1 }); assert.deepEqual(await linux(), { source: 'ac', percent: null });
    supply('BAT0', { type: 'Battery', status: 'Discharging', capacity: 63 }); supply('AC', { online: 0 }); assert.deepEqual(await linux(), { source: 'battery', percent: 63 }); supply('AC', { online: 1 }); assert.deepEqual(await linux(), { source: 'ac', percent: 63 });
    // each tool by its whole path where the system has one place for it (Windows looks in the current folder first, which may be a game's)
    const asked = []; await power('darwin', async (program) => { asked.push(program); return null; }); await power('win32', async (program) => { asked.push(program); return null; }); await nvidia(async (program) => { asked.push(program); return null; }, 'win32');
    assert.equal(asked[0], '/usr/bin/pmset'); assert.match(asked[1], /\\System32\\WindowsPowerShell\\v1\.0\\powershell\.exe$/); assert.match(asked[2], /\\System32\\nvidia-smi\.exe$/);
    assert.deepEqual(await nvidia(async () => 'NVIDIA GeForce RTX 5080 Laptop GPU, 621.47, 15.45, 52\n'), { name: 'NVIDIA GeForce RTX 5080 Laptop GPU', driver: '621.47', watts: 15.45, degrees: 52 });
    assert.deepEqual(await nvidia(async () => 'A card, 1.0, [N/A], [N/A]\n'), { name: 'A card', driver: '1.0', watts: null, degrees: null }); assert.equal(await nvidia(async () => null), null);
  }
} finally { for (const c of begun) if (c.exitCode === null && c.signalCode === null) c.kill('SIGKILL'); for (const s of servers) { s.closeAllConnections?.(); s.close(); } fs.rmSync(top, { recursive: true, force: true }); }
console.log('a debug run on its way: the names, the collector by the Worker\'s table and its own answers, a file to a place, a run to its places in order and once, what is put off and refused, the launcher with a program and with the host, the command line, signals, what is read, the computer\'s power');
