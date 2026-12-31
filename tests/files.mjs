// SPDX-License-Identifier: GPL-2.0-or-later
// tests/files.mjs <folder> <port file> <log file>: a web server on 127.0.0.1 for tests/store.sh, serving the
// folder's files (GET and HEAD, with their Content-Length), and writing each request to the log ("GET /a.exe").
//   /flip/<path>     the file with one byte changed (its 1000th, or its last): a download that is not the publisher's
//   /size/<n>/<path> the file, but a HEAD answers Content-Length <n>: a server that says another size
//   /slow/<path>     the file, 256 bytes every tenth of a second: a download to stop midway
//   /fail/<how>[,<how>...]/<path>  the file, but its first requests fail, one after another: a status (503), or reset (the
//                    connection is dropped)
//   anything else that is not a file: 404 (a dead link)
// Writes the port it listens on to <port file>.
import http from 'node:http';
import fs from 'node:fs';
import path from 'node:path';

const [, , dir, portFile, logFile] = process.argv;
const failed = new Map();   // (/fail: how many requests of a path have failed)
const server = http.createServer((req, res) => {
  fs.appendFileSync(logFile, `${req.method} ${req.url}\n`);
  let p = decodeURIComponent(new URL(req.url, 'http://x').pathname), flip = false, size = null, slow = false;
  if (p.startsWith('/flip/')) { flip = true; p = p.slice(5); }
  if (p.startsWith('/slow/')) { slow = true; p = p.slice(5); }
  const fail = p.match(/^\/fail\/([^/]+)(\/.*)$/);
  if (fail) {
    const how = fail[1].split(','), n = failed.get(p) ?? 0;
    if (n < how.length) {
      failed.set(p, n + 1);
      return how[n] === 'reset' ? req.socket.resetAndDestroy() : res.writeHead(Number(how[n])).end();
    }
    p = fail[2];
  }
  const m = p.match(/^\/size\/(\d+)(\/.*)$/); if (m) { size = Number(m[1]); p = m[2]; }
  const f = path.join(path.resolve(dir), path.normalize(p));
  if (!f.startsWith(path.resolve(dir) + path.sep) || !fs.existsSync(f) || !fs.statSync(f).isFile()) return res.writeHead(404).end();
  if (req.method === 'HEAD') return res.writeHead(200, { 'content-length': size ?? fs.statSync(f).size }).end();
  const data = fs.readFileSync(f);
  if (flip) data[Math.min(1000, data.length - 1)] ^= 1;
  if (!slow) return res.writeHead(200, { 'content-length': data.length }).end(data);
  res.writeHead(200, { 'content-length': data.length });
  let at = 0;
  const t = setInterval(() => { res.write(data.subarray(at, at + 256)); at += 256; if (at >= data.length) { clearInterval(t); res.end(); } }, 100);
  res.on('close', () => clearInterval(t));
});
server.listen(0, '127.0.0.1', () => fs.writeFileSync(portFile, String(server.address().port)));
