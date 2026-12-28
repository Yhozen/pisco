// SPDX-License-Identifier: GPL-2.0-or-later
// tests/page-reads.sh's second half: fixtures/bigread in headless Chrome from a folder, through a server of this
// test's own that passes each request on to tools/serve.mjs and counts it. A game's textures are the case: 700 KB out
// of a file of 50 MB, then 700 KB out of another. Each such read fetched the whole file, compressed by the server
// first: a second a texture. Checked:
//   - every byte the program reads is the file's: across the edge of a piece, in the last short piece, past the end;
//   - a file over 1 MiB is asked for by ranges only, each piece once, and no more of it than the pieces the reads touch;
//   - one read of a whole file is a request for each 16 MiB, not one for each MiB;
//   - a file of the folder comes as it is, not compressed, though the browser takes it compressed;
//   - a server that answers a Range with the whole file (200): right bytes, and the file asked for once;
//   - a file read a little at a time, as a video is, from a server a quarter of a second away: only its first piece is
//     waited for (each of its pieces was, in the middle of a frame), each piece is asked for once, and at most 4 after
//     the range;
//   - a file that is cut short, or removed, while the program runs: it reads what is there, then nothing, goes on,
//     and the page says which file it was.
//   node tests/page-reads.mjs <app.wasm's folder> <the program's folder>
import http from 'node:http'; import net from 'node:net'; import fs from 'node:fs'; import path from 'node:path'; import { spawn } from 'node:child_process'; import crypto from 'node:crypto';
import { asText } from '../web/image.mjs';
import { leave } from '../web/leave.mjs';
const [wasm, stage] = process.argv.slice(2).map((p) => path.resolve(p)), root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..'), M = 1 << 20;
let failed = 0; const ok = (what, good, got = '') => { if (!good) { failed = 1; console.log(`FAIL ${what}: ${got}`); } };
// the files: half noise, half zeros, so that any of them would shrink if it were compressed
const make = (name, size) => { const b = Buffer.alloc(size), key = crypto.createHash('sha256').update(name).digest(); for (let o = 0; o < size; o += 8192) crypto.createHash('shake256', { outputLength: 4096 }).update(key).update(String(o)).digest().copy(b, o); fs.writeFileSync(path.join(stage, name), b); return b; };
const data = { 'chunk.bin': make('chunk.bin', 40 * M + 777), 'small.bin': make('small.bin', 300000), 'whole.bin': make('whole.bin', 3 * M + 5), 'cut.bin': make('cut.bin', 5 * M), 'gone.bin': make('gone.bin', 3 * M), 'film.bin': make('film.bin', 16 * M) };
const fnv = (b) => { let h = 2166136261; const n = b.length & ~3; for (let i = 0; i < n; i += 4) h = Math.imul(h ^ b.readUInt32LE(i), 16777619) >>> 0; if (b.length & 3) { let x = 0; for (let i = n, s = 0; i < b.length; i++, s += 8) x |= b[i] << s; h = Math.imul(h ^ x, 16777619) >>> 0; } return h.toString(16).padStart(8, '0'); };
const port = () => new Promise((r) => { const s = net.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); }); });
const inner = await port(), outer = await port(), asked = [], FAR = 250;
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), String(inner), path.join(root, 'web'), wasm, stage, '--parent', String(process.pid)], { stdio: 'inherit' });
const between = http.createServer((req, res) => {
  const name = decodeURIComponent(req.url.split('/').pop()), headers = { ...req.headers }, range = headers.range, mine = data[name] && req.url.startsWith('/files/1/');
  if (mine) {
    // before the second range of these two is read, the file is another
    const before = asked.filter((a) => a.name === name).length;
    if (name === 'cut.bin' && before === 1) fs.truncateSync(path.join(stage, name), 2.5 * M + 3);
    if (name === 'gone.bin' && before === 1) fs.rmSync(path.join(stage, name));
    if (name === 'whole.bin') delete headers.range;
  }
  setTimeout(() => http.request({ host: '127.0.0.1', port: inner, path: req.url, method: req.method, headers }, (r) => {
    let bytes = 0; r.on('data', (d) => { bytes += d.length; });
    if (mine) { const a = { name, range, status: r.statusCode, encoding: r.headers['content-encoding'], takes: req.headers['accept-encoding'] }; asked.push(a); r.on('end', () => { a.bytes = bytes; }); }
    res.writeHead(r.statusCode, r.headers); r.pipe(res);
  }).on('error', () => res.destroy()).end(), mine && name === 'film.bin' ? FAR : 0);
}).listen(outer, '127.0.0.1');
const run = (args) => new Promise((r) => {
  const url = `http://127.0.0.1:${outer}/browser/index.html?wasm=/files/0/app.wasm&exe=/files/1/bigread.exe&args=${encodeURIComponent(asText(args))}`;
  const c = spawn(process.execPath, [path.join(root, 'tools/run-chrome.mjs')], { env: { ...process.env, URL: url, TIMEOUT: '180' } }); let out = '';
  c.stdout.on('data', (d) => { out += d; }); c.stderr.on('data', (d) => { out += d; }); c.on('close', (code) => r({ code, lines: out.replaceAll('\r', '').split('\n') }));
});
const of = (name) => asked.filter((a) => a.name === name), sum = (l) => l.reduce((n, a) => n + (a.bytes || 0), 0);
let fetched = '';
try {
  for (let i = 0; i < 100; i++) { try { await fetch(`http://127.0.0.1:${inner}/browser/index.html`, { method: 'HEAD' }); break; } catch { await new Promise((r) => setTimeout(r, 100)); } }
  const size = data['chunk.bin'].length, texture = 696320;
  const reads = [['chunk.bin', [9 * M + 4096, texture], [30 * M + 900000, texture], [17 * M, 131072], [9 * M + 4096, texture],   // (the first again)
    [5 * M - 3, 7], [size - 777, 777], [size - 5, 100], [size + 10, 50]],
  ['small.bin', [0, 300000], [299990, 100]], ['whole.bin', [M - 10, 20], [3 * M, 100], [2 * M, 1000]],
  ['cut.bin', [0, 1000], [2 * M, M], [4 * M, 10]], ['gone.bin', [0, 1000], [500, 500], [2 * M, 10]]];
  const there = { 'cut.bin': (o) => (o === 0 ? 5 * M : 2.5 * M + 3), 'gone.bin': (o) => (o < M ? 3 * M : 0) };
  const want = [], args = ['ranges'];
  reads.forEach(([name, ...rs], i) => {
    if (i) { args.push('--', name); want.push(`in ${name}`); } else args.push(name);
    for (const [o, n] of rs) { args.push(String(o), String(n)); const b = data[name].subarray(o, Math.max(o, Math.min(o + n, there[name]?.(o) ?? Infinity))); want.push(`range ${o} ${b.length} ${fnv(b)}`); }
  });
  let r = await run(args), got = r.lines.filter((l) => /^(range|in) /.test(l));
  ok('the bytes the program read', r.code === 0 && got.join('\n') === want.join('\n'), `status ${r.code}; ${want.map((w, i) => (got[i] === w ? null : `wanted "${w}", got "${got[i]}"`)).filter(Boolean).slice(0, 3).join('; ') || r.lines.slice(-4).join(' / ')}`);
  let c = of('chunk.bin');
  ok('chunk.bin: by ranges only', c.length > 0 && c.every((a) => a.range && a.status === 206), JSON.stringify(c));
  // the pieces these reads touch: 9; 30, 31; 17; 4, 5; 40 (777 bytes)
  ok('chunk.bin: the pieces the reads touch, once each', c.length <= 6 && sum(c) === 6 * M + 777, `${c.length} requests, ${sum(c)} bytes of ${size}`);
  fetched = `${c.length} requests and ${(sum(c) / M).toFixed(1)} MiB for ${reads[0].length - 1} reads of a file of 40 MiB`;
  // (a browser asks for a range as it is, so that only a file sent whole could come compressed)
  c = of('small.bin'); ok('small.bin: whole, once, not compressed', c.length === 1 && !c[0].range && sum(c) === 300000 && /\bgzip\b/.test(c[0].takes || '') && !c[0].encoding, JSON.stringify(c));
  c = of('whole.bin'); ok('whole.bin: asked for by a range, answered whole (200), once', c.length === 1 && c[0].range && c[0].status === 200, JSON.stringify(c));
  ok('cut.bin: the page says that it changed', r.lines.some((l) => l === `pisco: cut.bin changed while the app ran (${5 * M} bytes before, ${2.5 * M + 3} now)`), r.lines.filter((l) => /^pisco/.test(l)).join(' / '));
  ok('gone.bin: the page says that it could not be read', r.lines.some((l) => l === 'pisco: gone.bin could not be read (HTTP 404) while the app ran'), r.lines.filter((l) => /^pisco/.test(l)).join(' / '));
  asked.length = 0; r = await run(['once', 'chunk.bin']); c = of('chunk.bin');
  ok('the whole file with one read', r.code === 0 && r.lines.includes(`once ${size} ${fnv(data['chunk.bin'])}`), `status ${r.code}; ${r.lines.slice(-4).join(' / ')}`);
  ok('one read of 40 MiB: three requests', c.length === 3 && sum(c) === size, `${c.length} requests, ${sum(c)} bytes`);
  // 6 MiB in 64 KB reads, 40 ms apart: a piece lasts 0.7 s. It starts 70,000 bytes before a piece's end, as Prey's does
  const from = 3 * M - 70000, film = 6 * M;
  asked.length = 0; r = await run(['stream', 'film.bin', String(from), String(film), '40']); c = of('film.bin');
  const waits = r.lines.find((l) => l.startsWith('waits'))?.split(' ').slice(1).map(Number) ?? [];
  const ps = c.flatMap((a) => { const [x, y] = (a.range ?? 'bytes=0--1').slice(6).split('-').map(Number), l = []; for (let i = x / M; i <= y / M; i++) l.push(i); return l; });
  ok('a film: its bytes', r.code === 0 && r.lines.includes(`stream ${from} ${film} ${fnv(data['film.bin'].subarray(from, from + film))}`), `status ${r.code}; ${r.lines.slice(-4).join(' / ')}`);
  ok('a film: each piece asked for once, and at most 4 after its end', new Set(ps).size === ps.length && Math.min(...ps) === 2 && Math.max(...ps) <= 8 + 4 && ps.length >= 7, JSON.stringify(ps));
  ok(`a film from ${FAR} ms away: waited for where it starts, not at each piece`, waits.length >= 1 && waits.length <= 2, `${waits.length} waits (${waits.join(', ')} ms) for ${ps.length} pieces`);
  fetched += `; a film of 6 MiB ${FAR} ms away: ${waits.length} read${waits.length === 1 ? '' : 's'} waited (${waits.join(', ')} ms)`;
} finally { server.kill(); between.close(); between.closeAllConnections(); for (const n of Object.keys(data)) fs.rmSync(path.join(stage, n), { force: true }); }
if (!failed) console.log(`the page: ${fetched}; a whole one in 3 requests; a server without ranges, a file cut short and one removed`);
leave(failed);
