// SPDX-License-Identifier: GPL-2.0-or-later
// tests/file-waits.sh's second half: fixtures/file-waits in Node with a slow disk (tests/slow-reads.mjs), and in
// headless Chrome through a server that answers a read of slow*.bin LATE ms late. Its lines must be
// fixtures/file-waits/expected.txt, and its times:
//   - while a read waits, no call of another thread on other files, and no event, takes a quarter of that wait;
//   - four reads by one handle at offsets of their own take less than two waits, not four;
//   - a handle closed while it is read is closed at once.
//   node tests/file-waits.mjs <app.wasm's folder> <the program's folder> <node|chrome>
import http from 'node:http'; import net from 'node:net'; import fs from 'node:fs'; import path from 'node:path'; import { spawn } from 'node:child_process';
import { leave } from '../web/leave.mjs';
const [wasm, stage] = process.argv.slice(2, 4).map((p) => path.resolve(p)), how = process.argv[4], root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..'), LATE = 600;
const words = (size) => { const b = Buffer.alloc(size); for (let i = 0; i < size / 4; i++) b.writeUInt32LE((Math.imul(i, 2654435761 | 0) + 7) >>> 0, i * 4); return b; };
for (const [name, size] of [['slow.bin', 8], ['slow2.bin', 2], ['slow3.bin', 2], ['slow4.bin', 2], ['slow5.bin', 2], ['slow6.bin', 2], ['slow7.bin', 2], ['plain.bin', 4]]) fs.writeFileSync(path.join(stage, name), words(size << 20));
fs.writeFileSync(path.join(stage, 'fast.bin'), words(65536));
const run = (cmd, env) => new Promise((r) => {
  const c = spawn(process.execPath, cmd, { env: { ...process.env, SW_STRICT: '1', ...env }, timeout: 180000 }); let out = '';
  c.stdout.on('data', (d) => { out += d; }); c.stderr.on('data', (d) => { out += d; }); c.on('close', (code) => r({ code, lines: out.replaceAll('\r', '').split('\n').filter((l) => l && !/^(gpu|storage): /.test(l)) }));
});
const port = () => new Promise((r) => { const s = net.createServer().listen(0, '127.0.0.1', () => { const p = s.address().port; s.close(() => r(p)); }); });
let r;
if (how === 'node') r = await run(['--import', path.join(root, 'tests/slow-reads.mjs'), path.join(root, 'web/run-node.mjs'), path.join(wasm, 'app.wasm'), path.join(stage, 'file-waits.exe')], { SLOW_READS_MS: String(LATE) });
else {
  const inner = await port(), outer = await port();
  const server = spawn(process.execPath, [path.join(root, 'tools/serve.mjs'), String(inner), path.join(root, 'web'), wasm, stage, '--parent', String(process.pid)], { stdio: 'inherit' });
  const between = http.createServer((req, res) => {
    const late = /^\/files\/1\/slow[^/?]*$/.test(req.url) ? LATE : 0;   // (the bytes; not ?stat)
    setTimeout(() => http.request({ host: '127.0.0.1', port: inner, path: req.url, method: req.method, headers: req.headers }, (x) => { res.writeHead(x.statusCode, x.headers); x.pipe(res); }).on('error', () => res.destroy()).end(), late);
  }).listen(outer, '127.0.0.1');
  try {
    for (let i = 0; i < 100; i++) { try { await fetch(`http://127.0.0.1:${inner}/browser/index.html`, { method: 'HEAD' }); break; } catch { await new Promise((f) => setTimeout(f, 100)); } }
    r = await run([path.join(root, 'tools/run-chrome.mjs')], { URL: `http://127.0.0.1:${outer}/browser/index.html?wasm=/files/0/app.wasm&exe=/files/1/file-waits.exe&SW_STRICT=1`, TIMEOUT: '170' });
  } finally { server.kill(); between.close(); between.closeAllConnections(); }
}
const want = fs.readFileSync(path.join(root, 'fixtures/file-waits/expected.txt'), 'utf8').trim().split('\n'), got = r.lines.filter((l) => !l.startsWith('ms ')), ms = Object.fromEntries(r.lines.filter((l) => l.startsWith('ms ')).map((l) => [l.split(' ')[1], l.split(' ').slice(2).map(Number)]));
const wrong = [], calls = ['GetFileSizeEx', 'ReadFile', 'CreateFile', 'WriteFile', 'GetFileAttributes', 'CloseHandle', 'an event'];
if (r.code !== 0 || got.join('\n') !== want.join('\n')) wrong.push(`status ${r.code}; ${want.map((w, i) => (got[i] === w ? null : `wanted "${w}", got "${got[i]}"`)).filter(Boolean).slice(0, 4).join('; ') || got.slice(want.length).slice(-4).join(' / ')}`);
const [wait, ...longest] = ms.others ?? [], rounds = longest.pop();
if (!(wait >= LATE)) wrong.push(`the read of slow.bin did not wait: ${wait} ms`);
calls.forEach((c, i) => { if (!(longest[i] < wait / 4)) wrong.push(`${c} took ${longest[i]} ms while another file's read waited ${wait}`); });
if (!(ms.together?.[0] < 2 * LATE)) wrong.push(`four reads by one handle took ${ms.together} ms, of ${LATE} each`);
if (!(ms.closed?.[0] < LATE / 4 && ms.closed[1] === 1)) wrong.push(`a handle closed while it was read took ${ms.closed?.[0]} ms`);
if (wrong.length) { console.log(`file-waits, ${how}:`); for (const w of wrong) console.log(`  ${w}`); process.exit(1); }
console.log(`file-waits, ${how}: ${got.length} lines as expected; while a read waited ${wait} ms, the longest of ${rounds} rounds of other threads' calls took ${Math.max(...longest)} ms; four reads by one handle ${ms.together[0]} ms`);
leave(0);
