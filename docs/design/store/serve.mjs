// SPDX-License-Identifier: GPL-2.0-or-later
// The mocks' server: node serve.mjs <port> <kit> <app image>... (serve.sh starts it).
// What tools/serve.mjs of pisco 0.2.0 does for the page (the headers shared memory needs; an app image's files below
// /files/<n>/, its C: drive below /files/<n>/c/), plus the mocks at /store/ and a type for CSS and media, which
// tools/serve.mjs did not send then (docs/folded.md#store-engineering-asks). Only on 127.0.0.1.
import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import { pathToFileURL } from 'node:url';
const [port, kit, ...apps] = process.argv.slice(2);
const { isImageDir, openImageDir } = await import(pathToFileURL(path.join(kit, 'web/image.mjs')).href);
const here = path.dirname(new URL(import.meta.url).pathname);
const types = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript', '.css': 'text/css', '.json': 'application/json', '.wasm': 'application/wasm',
  '.png': 'image/png', '.webp': 'image/webp', '.jpg': 'image/jpeg', '.svg': 'image/svg+xml', '.mp4': 'video/mp4', '.webm': 'video/webm', '.wgsl': 'text/plain', '.md': 'text/plain; charset=utf-8' };
const head = { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp', 'Cross-Origin-Resource-Policy': 'same-origin', 'Content-Type': 'text/plain' };
const images = new Map();
const imageOf = (n) => { if (!images.has(n)) images.set(n, isImageDir(apps[n]).then((is) => (is ? openImageDir(apps[n], { wasm: false }) : null))); return images.get(n); };
function sendFile(res, file, req) {
  fs.stat(file, (err, st) => {
    if (err || !st.isFile()) { res.writeHead(404, head).end(); return; }
    const type = types[path.extname(file).toLowerCase()] || 'application/octet-stream';
    const range = req.headers.range?.match(/bytes=(\d+)-(\d*)/);   // video seeks
    if (range) { const a = +range[1], b = range[2] ? +range[2] : st.size - 1;
      res.writeHead(206, { ...head, 'Content-Type': type, 'Content-Range': `bytes ${a}-${b}/${st.size}`, 'Content-Length': b - a + 1, 'Accept-Ranges': 'bytes' }); fs.createReadStream(file, { start: a, end: b }).pipe(res); return; }
    res.writeHead(200, { ...head, 'Content-Type': type, 'Content-Length': st.size, 'Accept-Ranges': 'bytes', 'Cache-Control': 'no-cache' }); fs.createReadStream(file).pipe(res);
  });
}
// a path below a folder, matched without regard to case (as tools/serve.mjs, for Windows apps), never above it
function below(base, p) {
  let file = path.resolve(base);
  for (const part of path.normalize(p).split(path.sep).filter(Boolean)) {
    if (part === '..') return null;
    let list = []; try { list = fs.readdirSync(file); } catch {}
    file = path.join(file, list.find((f) => f.toLowerCase() === part.toLowerCase()) || part);
  }
  return file.startsWith(path.resolve(base)) ? file : null;
}
http.createServer(async (req, res) => {
  const url = new URL(req.url, 'http://x'), p = decodeURIComponent(url.pathname), query = url.search;
  if (p === '/' ) { res.writeHead(302, { ...head, Location: '/store/' }).end(); return; }
  if (p.startsWith('/store')) { const f = below(here, p.slice(6) || '/'); sendFile(res, f && fs.existsSync(f) && fs.statSync(f).isDirectory() ? path.join(f, 'index.html') : f, req); return; }
  const m = p.match(/^\/files\/(\d+)(\/.*)$/);
  if (m && apps[+m[1]]) {
    if (/^\/c(\/|$)/.test(m[2])) {
      const image = await imageOf(+m[1]).catch(() => null);
      if (image) {
        const d = image.drive, name = m[2].slice(3);
        if (query === '?stat') { const s = d.stat(name); res.writeHead(s === -1 ? 404 : 200, head).end(s === -1 ? '' : String(s)); return; }
        if (query === '?list') { const l = d.list(name); res.writeHead(l === null ? 404 : 200, head).end(l ?? ''); return; }
        if (query === '?link') { const t = d.link(name); res.writeHead(t === null ? 404 : 200, head).end(t ?? ''); return; }
        if (query === '?exec') { res.writeHead(200, head).end(String(d.exec(name))); return; }
        const data = d.read(name); if (!data) { res.writeHead(404, head).end(); return; }
        res.writeHead(200, { ...head, 'Content-Type': 'application/octet-stream', 'Content-Length': data.length }).end(data); return;
      }
    }
    const f = below(apps[+m[1]], m[2]);
    if (f && query === '?stat') { fs.stat(f, (e, st) => res.writeHead(e ? 404 : 200, head).end(e ? '' : String(st.isDirectory() ? -2 : st.size))); return; }
    sendFile(res, f, req); return;
  }
  sendFile(res, below(path.join(kit, 'web'), p), req);   // the page: /browser/, /gpu/, image.mjs, ...
}).listen(+port, '127.0.0.1', () => console.log(`the store's mocks: http://127.0.0.1:${port}/store/  (Chrome; Ctrl-C stops)`));
