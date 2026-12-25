// SPDX-License-Identifier: GPL-2.0-or-later
// tests/serve-cache.mjs: what tools/serve.mjs tells the browser to keep. A file of a folder given on the command
// line (/files/<n>/: an app's own files, on this machine's disk) is not kept at all (`no-store`), whole or as a
// Range, and is sent as it is, not compressed; a file named by its hash never changes; the page's own files are
// checked each time, and compressed. A browser kept a copy of every file an app read from such a folder, a second copy
// of a game on the disk, and never used it: the server sends no validator, so each read was asked again.
//   node tests/serve-cache.mjs
import net from 'node:net'; import { spawn } from 'node:child_process'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { leave } from '../web/leave.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
let fail = 0; const ok = (what, good, got) => { console.log(`${good ? 'ok  ' : 'FAIL'} ${what}${good ? '' : `: ${got}`}`); if (!good) fail = 1; };
const dir = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-serve-cache-')), hash = 'ab'.repeat(32);
fs.writeFileSync(path.join(dir, 'data.bin'), Buffer.alloc(5000, 7));
fs.writeFileSync(path.join(dir, 'notes.txt'), 'kept by nobody\n'.repeat(400));
fs.mkdirSync(path.join(dir, 'blobs/sha256'), { recursive: true }); fs.writeFileSync(path.join(dir, 'blobs/sha256', hash), Buffer.alloc(100, 1));
const port = await new Promise((r) => { const s = net.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); }); });
const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), String(port), path.join(root, 'web'), dir], { stdio: 'inherit' });
try {
  const at = `http://127.0.0.1:${port}`;
  for (let i = 0; i < 100; i++) { try { await fetch(at + '/browser/index.html', { method: 'HEAD' }); break; } catch { await new Promise((r) => setTimeout(r, 100)); } }
  const get = async (p, headers = {}) => { const r = await fetch(at + p, { headers }); const b = Buffer.from(await r.arrayBuffer()); return { status: r.status, cache: r.headers.get('cache-control'), encoding: r.headers.get('content-encoding'), tag: r.headers.get('etag'), isolated: r.headers.get('cross-origin-embedder-policy'), bytes: b.length }; };
  let r = await get('/files/0/data.bin');
  ok('a file of a given folder: whole, and not kept (no-store)', r.status === 200 && r.bytes === 5000 && r.cache === 'no-store', JSON.stringify(r));
  r = await get('/files/0/data.bin', { Range: 'bytes=10-19' });
  ok('a Range of it: its 10 bytes, and not kept', r.status === 206 && r.bytes === 10 && r.cache === 'no-store', JSON.stringify(r));
  r = await get('/files/0/notes.txt', { 'Accept-Encoding': 'gzip' });
  ok('a file of it that would shrink: sent as it is all the same, and not kept', r.status === 200 && r.bytes === 6000 && r.cache === 'no-store' && r.encoding === null, JSON.stringify(r));
  r = await get(`/files/0/blobs/sha256/${hash}`);
  ok('a file named by its hash: never changes', r.status === 200 && /immutable/.test(r.cache || ''), JSON.stringify(r));
  r = await get(`/files/0/blobs/sha256/${hash}`, { Range: 'bytes=10-19' });
  ok('a Range of it: its hash as its validator (a browser keeps no range without one)', r.status === 206 && r.bytes === 10 && /immutable/.test(r.cache || '') && r.tag === `"${hash}"`, JSON.stringify(r));
  r = await get(`/files/0/blobs/sha256/${hash}`, { Range: 'bytes=10-19', 'If-Range': `"${hash}"` });
  ok('a Range if it is still that body: the range', r.status === 206 && r.bytes === 10, JSON.stringify(r));
  r = await get(`/files/0/blobs/sha256/${hash}`, { Range: 'bytes=10-19', 'If-Range': `"${hash}-br"` });
  ok('a Range of its compressed body: the whole file, not bytes of another body', r.status === 200 && r.bytes === 100, JSON.stringify(r));
  r = await get('/browser/index.html', { 'Accept-Encoding': 'gzip' });
  ok('the page: checked each time (no-cache), compressed, with the isolation headers', r.status === 200 && r.cache === 'no-cache' && r.encoding === 'gzip' && r.isolated === 'require-corp', JSON.stringify(r));
} finally { server.kill(); fs.rmSync(dir, { recursive: true, force: true }); }
console.log(fail ? 'serve-cache: FAILED' : 'serve-cache: ok');
leave(fail);
