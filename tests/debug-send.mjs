// SPDX-License-Identifier: GPL-2.0-or-later
// tests/debug-send.mjs: a debug run on its way (docs/debug-runs.md): the names and addresses (web/debug/names.js), the collector
// (tools/debug/collect.mjs) by the table the Worker answers too (tests/debug-addresses.json), one file to a place (web/debug/put.js),
// a run's files to its places (tools/debug/send.mjs), and the launcher with a program made up here (tools/debug/launch.mjs). No GPU, no app.
import assert from 'node:assert/strict'; import fs from 'node:fs'; import http from 'node:http'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib';
import { addressOf, MOST, placeOf, RUN, runName } from '../web/debug/names.js'; import { put } from '../web/debug/put.js';
import { collector } from '../tools/debug/collect.mjs'; import { filesOf, nameOf, placeAt, placesOf, runsIn, sendRun } from '../tools/debug/send.mjs';
import { added, launch, Log, marked } from '../tools/debug/launch.mjs'; import { nvidia, power } from '../tools/debug/machine.mjs';
import { between, readRun, said as saidOf } from '../tools/debug-run.mjs';

const top = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-debug-send-')), servers = []; let made = 0;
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
    await new Promise((go) => { const r = http.request(`${url}/runs/20261230-141502-other/files/half.json`, { method: 'PUT', headers: { 'content-length': '100000' } }); r.on('error', () => {}); r.write(Buffer.alloc(1000)); setTimeout(() => { r.destroy(); setTimeout(go, 100); }, 100); });
    assert(!all(runs).some((n) => n.includes('half') || n.endsWith('.part')), all(runs).join(' '));
  }
  { // a disk that is nearly full: later, and it says so once for each file
    const runs = dir(), said = [], url = await listen(collector({ runs, least: Infinity, say: (s) => said.push(s) })), a = await ask(`${url}/runs/20261230-141502-full/files/a.json`);
    assert.deepEqual([a.status, a.headers['retry-after']], [503, '10']); assert.deepEqual(all(runs), []); assert.equal(said.length, 1); assert.match(said[0], /20261230-141502-full\/files\/a\.json is not kept: the disk is nearly full/);
  }
  { // one file to a place: kept, there already, later, refused
    const runs = dir(), url = await listen(collector({ runs })), at = { run: '20261230-141502-puts', kind: 'files', name: 'a.json' }, bytes = Buffer.from('{}');
    assert.deepEqual(await put({ url, key: null }, at, bytes), { kept: true, there: false }); assert.deepEqual(await put({ url, key: null }, at, bytes), { kept: true, there: true });
    assert.deepEqual(await put({ url, key: null }, { ...at, name: 'A.json' }, bytes), { refused: 404 });
    const full = await listen(collector({ runs: dir(), least: Infinity })); assert.deepEqual(await put({ url: full, key: null }, at, bytes), { later: true, wait: 10, why: '503' });
    const closed = http.createServer(); const gone = await new Promise((go) => closed.listen(0, '127.0.0.1', () => { const u = `http://127.0.0.1:${closed.address().port}`; closed.close(() => go(u)); }));
    const none = await put({ url: gone, key: null }, at, bytes); assert.equal(none.later, true); assert.equal(none.wait, null);
    // the key goes in the request, and what a place answers is read by its status alone
    const seen = [], answers = (status, headers = {}) => async (u, o) => { seen.push([u, o.method, o.headers.authorization]); return new Response('x', { status, headers }); };
    assert.deepEqual(await put({ url: 'https://a.place', key: 'pisco_k' }, at, bytes, { fetch: answers(201) }), { kept: true, there: false }); assert.deepEqual(seen[0], ['https://a.place/runs/20261230-141502-puts/files/a.json', 'PUT', 'Bearer pisco_k']);
    assert.deepEqual(await put(here, at, bytes, { fetch: answers(429, { 'retry-after': '60' }) }), { later: true, wait: 60, why: '429' }); assert.equal(seen.at(-1)[2], undefined);
    for (const [status, is] of [[408, { later: true, wait: null, why: '408' }], [500, { later: true, wait: null, why: '500' }], [401, { refused: 401 }], [413, { refused: 413 }], [411, { refused: 411 }]]) assert.deepEqual(await put(here, at, bytes, { fetch: answers(status) }), is);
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
    assert.deepEqual(await sendRun({ folder: f2, places: [here], send: q.send, say: (s) => lines.push(s) }), [{ place: 'a.place', kept: 0, refused: 0, left: 2 }]); assert.equal(q.asked.length, 1); assert.match(lines[0], /does not know this key/);
    assert.equal((await sendRun({ folder: f2, places: [here], send: fake().send }))[0].kept, 2);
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
  { // a run made by hand has a name from when it began, the same each time; the places of a file; a key only where it is safe
    const folder = aRun(path.join(dir(), 'by-hand')), name = nameOf(folder); assert.match(name, /^20261230-141502-[a-z0-9]{6}$/); assert.equal(nameOf(folder), name); assert.equal(nameOf(path.join(top, '20261230-141502-order')), '20261230-141502-order');
    assert.deepEqual(runsIn(path.dirname(folder)), [folder]); assert.deepEqual(runsIn(path.join(top, 'none')), []);
    const d = dir(); fs.writeFileSync(path.join(d, 'key'), ' pisco_secret\n'); fs.writeFileSync(path.join(d, 'empty'), '\n');
    fs.writeFileSync(path.join(d, 'debug.json'), JSON.stringify({ to: [{ url: 'https://a.place/' }, { url: 'https://b.place', key: 'key' }, { url: 'http://127.0.0.1:8460' }] }));
    assert.deepEqual(placesOf(path.join(d, 'debug.json')), [{ url: 'https://a.place', name: 'a.place', key: null }, { url: 'https://b.place', name: 'b.place', key: 'pisco_secret' }, { url: 'http://127.0.0.1:8460', name: '127.0.0.1:8460', key: null }]);
    assert.throws(() => placeAt('http://a.place', path.join(d, 'key')), /a place is https/); assert.throws(() => placeAt('ftp://127.0.0.1'), /a place is https/); assert.throws(() => placeAt('https://a.place', path.join(d, 'empty')), /no key in it/);
  }
  { // what a program printed: whole lines, each with its time, and of a very long log its start and its end
    let t = 0; const log = new Log(() => t); log.write(1, Buffer.from('one\r\ntw')); t = 5; log.write(2, Buffer.from('err\n')); log.write(1, Buffer.from([0x6f, 0x20, 0xc3])); t = 9; log.write(1, Buffer.from([0xa9, 0x0a, 0x65, 0x6e, 0x64])); log.end();
    assert.deepEqual([...log.head, ...log.tail], [[0, 1, 'one'], [5, 2, 'err'], [9, 1, 'two é'], [9, 1, 'end']]); assert.equal(log.text(-1), '1\t1\tone\n6\t2\terr\n10\t1\ttwo é\n10\t1\tend\n'); assert.deepEqual(log.last(2), ['two é', 'end']);
    const long = new Log(() => 0), line = 'x'.repeat(1 << 20); for (let i = 0; i < 40; i++) long.line(1, `${i} ${line}`);
    assert.equal(long.lines, 40); assert(long.left > 20 && long.left < 30); assert.equal(long.head[0][2].split(' ')[0], '0'); assert.equal(long.tail.at(-1)[2].split(' ')[0], '39'); assert.match(long.text(0), /\n\t\t\(\d+ lines left out\)\n/);
    assert.throws(() => marked('Begin=x'), /--mark/); assert.throws(() => added('end.json=x'), /--add/); assert.throws(() => added('a/b.json=x'), /--add/); assert.deepEqual(added('report.json=a=b'), { name: 'report.json', from: 'a=b' });
  }
  { // the launcher with a program of this computer: its log, its marks, its end, what is added, and all of it at the collector
    const runs = dir(), url = await listen(collector({ runs })), d = dir(), folder = path.join(d, 'runs', '20261230-141502-launch'), reports = path.join(d, 'reports'); fs.mkdirSync(reports);
    fs.writeFileSync(path.join(reports, 'old.json'), '{"old":1}'); fs.utimesSync(path.join(reports, 'old.json'), 1, 1);
    fs.writeFileSync(path.join(d, 'prog.mjs'), `import fs from 'node:fs'; console.log('loading /Users/somebody/game'); console.log('flight begins'); await new Promise((r) => setTimeout(r, 150)); console.error('flight ends'); fs.writeFileSync(${JSON.stringify(path.join(reports, 'new.json'))}, '{"fps":60}'); console.log('flight begins'); process.exit(3);`);
    const out = { write() {} }, said = [];
    const r = await launch({ command: [process.execPath, path.join(d, 'prog.mjs'), '/Users/somebody/x'], folder, outside: true, tags: 'host=outside', note: 'a try', marks: [marked('begin=^flight begins'), marked('end=flight ends')], add: [added(`report.json=${reports}`), added(`none.json=${path.join(d, 'none')}`)], places: [placeAt(url)], say: (s) => said.push(s), out, err: out });
    assert.equal(r.code, 3); assert.deepEqual(r.sent, [{ place: new URL(url).host, kept: 5, refused: 0, left: 0 }]);
    assert.deepEqual(all(path.join(runs, '20261230-141502-launch')), ['files/end.json', 'files/log.txt.gz', 'files/machine.json', 'files/report.json', 'files/start.json']);
    const run = readRun(path.join(runs, '20261230-141502-launch')), { start, end } = run, logText = zlib.gunzipSync(fs.readFileSync(path.join(runs, '20261230-141502-launch/files/log.txt.gz'))).toString();
    assert.equal(start.outside, true); assert.deepEqual(start.tags, { host: 'outside' }); assert.equal(start.app.name, path.basename(process.execPath, path.extname(process.execPath))); assert(!JSON.stringify(start).includes('somebody')); assert(!logText.includes('somebody')); assert(!JSON.stringify(end).includes('somebody'));
    assert.deepEqual([end.code, end.signal, end.note, end.added, end.log], [3, null, 'a try', ['report.json'], { lines: 4, left_out: 0 }]); assert.deepEqual(end.marks.map((m) => m.name), ['begin', 'end', 'begin']); assert(end.marks[1].at - end.marks[0].at >= 100);
    assert.deepEqual(end.last, ['loading /Users/~/game', 'flight begins', 'flight ends', 'flight begins']); assert.deepEqual(logText.split('\n').map((l) => l.split('\t').slice(1).join(' ')), ['1 loading /Users/~/game', '1 flight begins', '2 flight ends', '1 flight begins', '']);
    assert.equal(fs.readFileSync(path.join(runs, '20261230-141502-launch/files/report.json'), 'utf8'), '{"fps":60}'); assert(said.some((s) => /none\.json is not added/.test(s))); assert(said.some((s) => /5 files kept/.test(s)));
    // what is read of it
    const lines = saidOf(folder); assert.match(lines[0], /host=outside {2}a program of the computer's own/); assert(!lines[0].includes('cut short')); assert.match(lines.at(-1), /ended with 3 after [\d.]+ s; marks: begin [\d.]+ s, end [\d.]+ s, begin [\d.]+ s/);
    const part = between(run, { fromMark: 'begin', toMark: 'end' }); assert(part.to > part.from); assert.deepEqual(between(run, {}), {}); assert.throws(() => between(run, { fromMark: 'none' }), /no mark "none" \(its marks: begin, end\)/);
    assert.equal(between(run, { fromMark: 'end', toMark: 'begin' }).to, end.marks[2].at / 1000);   // (the first of the other after it)
    // a program that is not there: said, and the run says so too
    const f2 = path.join(d, 'runs', '20261230-141502-absent'), r2 = await launch({ command: [path.join(d, 'no-such-program')], folder: f2, outside: true, say: (s) => said.push(s), out, err: out });
    assert.equal(r2.code, 127); assert.match(readRun(f2).end.failed, /ENOENT/); assert(said.some((s) => /did not start/.test(s)));
    // tags that are none: nothing is started
    await assert.rejects(launch({ command: ['x'], folder: path.join(d, 'bad'), tags: 'Bad' }), /"Bad" is not <name>=<value>/); assert(!fs.existsSync(path.join(d, 'bad')));
  }
  { // the computer's power, as its own tools say it
    const mac = (text) => power('darwin', async () => text);
    assert.deepEqual(await mac("Now drawing from 'AC Power'\n -InternalBattery-0 (id=1)\t89%; charged; 0:00 remaining present: true\n"), { source: 'ac', percent: 89 });
    assert.deepEqual(await mac("Now drawing from 'Battery Power'\n -InternalBattery-0 (id=1)\t41%; discharging; 3:10 remaining present: true\n"), { source: 'battery', percent: 41 }); assert.equal(await mac(null), null);
    assert.deepEqual(await mac("Now drawing from 'AC Power'\n"), { source: 'ac', percent: null });   // (a Mac without a battery)
    const win = (text) => power('win32', async () => text); assert.deepEqual(await win('2 100\r\n'), { source: 'ac', percent: 100 }); assert.deepEqual(await win('1 57\r\n'), { source: 'battery', percent: 57 }); assert.deepEqual(await win(''), { source: 'ac', percent: null }); assert.equal(await win(null), null);
    assert.equal(await power('sunos'), null);
    assert.deepEqual(await nvidia(async () => 'NVIDIA GeForce RTX 5080 Laptop GPU, 621.47, 15.45, 52\n'), { name: 'NVIDIA GeForce RTX 5080 Laptop GPU', driver: '621.47', watts: 15.45, degrees: 52 });
    assert.deepEqual(await nvidia(async () => 'A card, 1.0, [N/A], [N/A]\n'), { name: 'A card', driver: '1.0', watts: null, degrees: null }); assert.equal(await nvidia(async () => null), null);
  }
} finally { for (const s of servers) { s.closeAllConnections?.(); s.close(); } fs.rmSync(top, { recursive: true, force: true }); }
console.log('a debug run on its way: the names, the collector by the Worker\'s table, a file to a place, a run to its places in order and once, what is put off and refused, the launcher with a program, the computer\'s power');
