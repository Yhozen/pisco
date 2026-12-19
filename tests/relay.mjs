// SPDX-License-Identifier: GPL-2.0-or-later
// tests/relay.mjs: the relay a page's machine makes its network through (web/net-ws.mjs's protocol), in both servers:
// tools/serve.mjs (tools/net-relay.mjs) and pisco's own (crates/pisco/src/relay.rs, `pisco serve`). For each: a
// WebSocket from a page of its origin, its accept key as RFC 6455 says, bytes to a TCP echo server on this machine
// and back, a half-close both ways; a WebSocket from another origin refused; a name looked up, and one that is not.
//   node tests/relay.mjs [pisco binary]   (default target/release/pisco; skipped when it is not built)
import net from 'node:net'; import { spawn } from 'node:child_process'; import crypto from 'node:crypto'; import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { leave } from '../web/leave.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const pisco = process.argv[2] || path.join(root, 'target/release/pisco');
let fail = 0; const ok = (what, good, got) => { console.log(`${good ? 'ok  ' : 'FAIL'} ${what}${good ? '' : `: ${got}`}`); if (!good) fail = 1; };

const echo = net.createServer({ allowHalfOpen: true }, (s) => s.pipe(s)).listen(0, '127.0.0.1');
await new Promise((r) => echo.on('listening', r));

// a WebSocket to /net/tcp by hand (Node's own sends no Origin): what came back, as "<opcode>:<text>" words
const ws = (port, origin) => new Promise((resolve) => {
  const s = net.connect(port, '127.0.0.1'), key = crypto.randomBytes(16).toString('base64'); let buf = Buffer.alloc(0), up = false; const got = [];
  const want = crypto.createHash('sha1').update(key + '258EAFA5-E914-47DA-95CA-C5AB0DC85B11').digest('base64');
  s.on('connect', () => s.write(`GET /net/tcp?host=127.0.0.1&port=${echo.address().port} HTTP/1.1\r\nHost: 127.0.0.1:${port}\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: ${key}\r\nSec-WebSocket-Version: 13\r\nOrigin: ${origin}\r\n\r\n`));
  const send = (op, d) => { const m = crypto.randomBytes(4), x = Buffer.from(d); for (let i = 0; i < x.length; i++) x[i] ^= m[i & 3]; s.write(Buffer.concat([Buffer.from([0x80 | op, 0x80 | x.length]), m, x])); };
  const timer = setTimeout(() => { resolve(`${got.join(' ')} (timed out)`); s.destroy(); }, 10000);
  s.on('data', (b) => {
    buf = Buffer.concat([buf, b]);
    if (!up) {
      const i = buf.indexOf('\r\n\r\n'); if (i < 0) return;
      const h = buf.subarray(0, i).toString(); buf = buf.subarray(i + 4);
      if (!h.startsWith('HTTP/1.1 101')) { clearTimeout(timer); resolve(h.split('\r\n')[0]); s.destroy(); return; }
      if (!h.includes(`Sec-WebSocket-Accept: ${want}`)) got.push('bad-accept');
      up = true;
    }
    while (buf.length >= 2 && buf.length >= 2 + (buf[1] & 127)) {
      const op = buf[0] & 15, n = buf[1] & 127, d = buf.subarray(2, 2 + n).toString(); buf = buf.subarray(2 + n);
      got.push(`${op}:${op === 8 ? '' : d}`);
      if (d === 'open') send(2, 'hello');
      else if (op === 2) send(1, 'end');               // the echo server then ends too
      else if (d === 'end') { clearTimeout(timer); s.end(Buffer.from([0x88, 0x80, 0, 0, 0, 0])); resolve(got.join(' ')); }
    }
  });
  s.on('error', () => {});
});

async function check(name, port) {
  ok(`${name}: bytes there and back, then the end both ways`, (await ws(port, `http://127.0.0.1:${port}`)) === '1:open 2:hello 1:end', await ws(port, `http://127.0.0.1:${port}`));
  const other = await ws(port, 'http://another.example');
  ok(`${name}: another origin refused`, /^HTTP\/1.1 403/.test(other), other);
  const a = await fetch(`http://127.0.0.1:${port}/net/lookup?name=localhost`), at = await a.text();
  ok(`${name}: localhost looked up`, a.status === 200 && JSON.parse(at).includes('127.0.0.1'), `${a.status} ${at}`);
  const b = await fetch(`http://127.0.0.1:${port}/net/lookup?name=no-such-name.invalid`);
  ok(`${name}: no such name: 404`, b.status === 404, b.status);
}
const until = async (port) => { for (let i = 0; i < 100; i++) { if (await fetch(`http://127.0.0.1:${port}/`).then(() => true, () => false)) return; await new Promise((r) => setTimeout(r, 100)); } };

const p1 = 20000 + Math.floor(Math.random() * 20000);
const serve = spawn('node', [path.join(root, 'tools/serve.mjs'), String(p1), path.join(root, 'web')], { stdio: 'ignore' });
await until(p1); await check('tools/serve.mjs', p1); serve.kill();

if (fs.existsSync(pisco)) {
  const p2 = p1 + 1, home = fs.mkdtempSync(path.join(os.tmpdir(), 'pisco-relay-'));
  const ps = spawn(pisco, ['serve'], { stdio: 'ignore', env: { ...process.env, PISCO_PORT: String(p2), PISCO_HOME: home } });
  await until(p2); await check('pisco serve', p2); ps.kill(); fs.rmSync(home, { recursive: true, force: true });
} else console.log(`skip pisco serve: ${pisco} is not built`);
echo.close();
leave(fail);
