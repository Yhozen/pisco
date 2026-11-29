// SPDX-License-Identifier: GPL-2.0-or-later
// A static server with the headers shared memory needs (cross-origin isolation).
// node tools/serve.mjs <port> <dir>... [--capture <out.mp4>] [--shots <dir>] — the first dir is the root;
// /files/<n>/ maps to the n-th extra dir. With --capture, the page's presented frames (POST /capture/frame) go to
// ffmpeg at a fixed frame rate by their timestamps (a frame is repeated or dropped so the video runs in real
// time), the audio (POST /capture/audio, stereo float) is kept beside it, and POST /capture/end writes <out.mp4>
// with both. With --shots, a frame the page sends under a name (POST /capture/shot: a session's checkpoint)
// is saved as <dir>/<name>.png.
// An extra dir that is an app image (web/image.mjs) is served as it is (index.json, blobs/...), and its C: drive, the
// file layers stacked, below /files/<n>/c/ (with ?stat and ?list as for a folder).
// With --home <path>, GET / is sent there (a preview behind a sign-in comes back to /: the link it was opened with).
// With --states <dir>, /state/<name> is a machine's state file there (web/state.mjs): GET it, PUT it (the page pushes
// the state it keeps in OPFS, and pulls one Node made: a stand-in for Turso's cloud). /npm/ is out/npm (the AgentFS SDK
// bundled for the page: docs/linux.md, snapshots).
// With --sync <url>, /sync/<path> is proxied to that Turso sync server's <url>/<path> (a database in Turso's cloud,
// libsql:// or https://, with SW_STATE_TOKEN sent as its auth token: the token stays on this server), so the page and
// Node reach it at <this server>/sync, on the same port as the page. With --sync <file.db> or --sync <dir>/, this server
// starts one itself, out/tools/tursodb --sync-server on a port of its own (tools/setup-turso.sh): one database, or one
// for each name below <dir>, at /sync/db/<name> (docs/research/state-sync.md).
import { isImageDir, openImageDir } from '../web/image.mjs';
import http from 'node:http'; import https from 'node:https'; import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import crypto from 'node:crypto'; import { Readable } from 'node:stream'; import { spawn } from 'node:child_process';
const argv = process.argv.slice(2);
const ci = argv.indexOf('--capture'); const captureOut = ci >= 0 ? argv.splice(ci, 2)[1] : null;
const si = argv.indexOf('--shots'); const shotsDir = si >= 0 ? argv.splice(si, 2)[1] : null;
const hoi = argv.indexOf('--home'); const home = hoi >= 0 ? argv.splice(hoi, 2)[1] : null;   // (GET / goes there: a preview's sign-in comes back to /)
const sti = argv.indexOf('--states'); const statesDir = sti >= 0 ? path.resolve(argv.splice(sti, 2)[1]) : null;
const syi = argv.indexOf('--sync'); const syncArg = syi >= 0 ? argv.splice(syi, 2)[1] : null;
let syncUp = null;   // the sync server's URL, which /sync/ goes to
if (syncArg && /^(https?|libsql):\/\//.test(syncArg)) syncUp = new URL(syncArg.replace(/^libsql:/, 'https:'));
else if (syncArg) {
  const tursodb = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../out/tools/tursodb'), port = 20000 + Math.floor(Math.random() * 20000);
  const dir = syncArg.endsWith('/') || (fs.existsSync(syncArg) && fs.statSync(syncArg).isDirectory());
  if (dir) fs.mkdirSync(syncArg, { recursive: true });
  const t = spawn(tursodb, ['--sync-server', `127.0.0.1:${port}`, ...(dir ? ['--sync-dir', path.resolve(syncArg)] : [path.resolve(syncArg)])], { stdio: ['ignore', 'ignore', 'inherit'] });
  t.on('exit', (c) => { console.log(`serve: the sync server ended (${c})`); process.exit(1); });
  process.on('exit', () => t.kill());
  for (const sig of ['SIGINT', 'SIGTERM']) process.on(sig, () => process.exit(0));
  syncUp = new URL(`http://127.0.0.1:${port}/`);
  console.log(`serve: a sync server for ${syncArg} at /sync${dir ? '/db/<name>' : ''} (tursodb on port ${port})`);
}
const npmDir = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../out/npm');
const [port, root, ...extra] = argv;
const types = { '.html': 'text/html', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.json': 'application/json', '.wgsl': 'text/plain' };
const FPS = 35; // Doom's tic rate; other apps get every 35th of a second
let cap = null, audioChunks = [], marks = []; // audio chunks (with their times) may come before the first frame
function captureFrame(meta, body) {
  // a frame cut short (the page stopped while sending it) or arriving after the end is dropped
  if (body.length !== meta.width * meta.height * 4 || cap?.ending) return;
  if (!cap) {
    const tmp = captureOut + '.video.mp4';
    const ff = spawn('ffmpeg', ['-y', '-loglevel', 'error', '-f', 'rawvideo', '-pix_fmt', meta.format.startsWith('bgra') ? 'bgra' : 'rgba', '-s', `${meta.width}x${meta.height}`, '-r', String(FPS), '-i', '-',
      '-vf', `scale=${meta.width * 2}:${meta.height * 2}:flags=neighbor`, '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', '-preset', 'veryfast', tmp], { stdio: ['pipe', 'inherit', 'inherit'] });
    cap = { ff, tmp, t0: meta.time, written: 0, last: null, frames: 0, done: new Promise((r) => ff.on('close', r)) };
  }
  if (cap.ending) return;   // a frame that arrives while the recording is being finished
  cap.frames++;
  // fill the video up to this frame's time with the previous frame, then this one
  const k = Math.round((meta.time - cap.t0) * FPS / 1000);
  while (cap.last && cap.written < k) { cap.ff.stdin.write(cap.last); cap.written++; }
  if (cap.written <= k) { cap.ff.stdin.write(body); cap.written++; }
  cap.last = body;
}
async function captureEnd() {
  if (!cap) return 'no frames';
  cap.ending = true; cap.ff.stdin.end(); await cap.done;
  const pcm = captureOut + '.audio.f32';
  // the audio track: each chunk at its time on the video's clock (gaps stay silent, as across a reload)
  const rate = audioChunks[0]?.rate || 48000, total = Math.ceil(cap.written / FPS * rate);
  const audio = new Float32Array(total * 2);
  for (const c of audioChunks) {
    const at = Math.round((c.time - cap.t0) / 1000 * rate), f = new Float32Array(c.data.buffer, c.data.byteOffset, c.data.length / 4);
    for (let i = 0; i < f.length / 2; i++) { const k = at + i; if (k >= 0 && k < total) { audio[2 * k] = f[2 * i]; audio[2 * k + 1] = f[2 * i + 1]; } }
  }
  let args = ['-y', '-loglevel', 'error', '-i', cap.tmp];
  if (audioChunks.length) {
    fs.writeFileSync(pcm, Buffer.from(audio.buffer));
    args = args.concat(['-f', 'f32le', '-ar', String(rate), '-ac', '2', '-i', pcm, '-c:v', 'copy', '-c:a', 'aac', '-b:a', '160k', '-shortest']);
  } else args = args.concat(['-c', 'copy']);
  fs.writeFileSync(captureOut + '.marks.json', JSON.stringify(marks.map((m) => ({ label: m.label, at: (m.time - cap.t0) / 1000 })), null, 1));
  args.push(captureOut);
  await new Promise((r) => spawn('ffmpeg', args, { stdio: 'inherit' }).on('close', r));
  for (const f of [cap.tmp, pcm]) fs.rmSync(f, { force: true });
  return `${captureOut}: ${cap.frames} frames presented, ${cap.written} video frames at ${FPS} fps, ${(audioChunks.reduce((n, c) => n + c.data.length, 0) / 8 / rate).toFixed(1)} s of audio, ${marks.length} marks`;
}
// A frame as an 8-bit RGB PNG (what the oracle's screenshots are: tools/oracle-wine/play.py): alpha is left out
function savePng(file, meta, body) {
  const { width: w, height: h } = meta, bgra = meta.format.startsWith('bgra'), rows = Buffer.alloc(h * (1 + 3 * w));
  for (let y = 0, o = 0; y < h; y++) { rows[o++] = 0; for (let x = 0, i = 4 * y * w; x < w; x++, i += 4) { rows[o++] = body[i + (bgra ? 2 : 0)]; rows[o++] = body[i + 1]; rows[o++] = body[i + (bgra ? 0 : 2)]; } }
  const chunk = (type, data) => { const b = Buffer.alloc(12 + data.length); b.writeUInt32BE(data.length, 0); b.write(type, 4, 'latin1'); data.copy(b, 8); b.writeUInt32BE(zlib.crc32(b.subarray(4, 8 + data.length)), 8 + data.length); return b; };
  const head = Buffer.alloc(13); head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head.set([8, 2, 0, 0, 0], 8);
  fs.mkdirSync(path.dirname(file), { recursive: true });
  fs.writeFileSync(file, Buffer.concat([Buffer.from('\x89PNG\r\n\x1a\n', 'latin1'), chunk('IHDR', head), chunk('IDAT', zlib.deflateSync(rows, { level: 6 })), chunk('IEND', Buffer.alloc(0))]));
}
function saveShot(meta, body) {
  if (!shotsDir) return 'not saved (the server has no --shots folder)';
  if (!/^[A-Za-z0-9_][A-Za-z0-9_.-]{0,63}$/.test(meta.name) || body.length !== 4 * meta.width * meta.height) return 'not saved (a name or a size the server does not take)';
  const file = path.join(shotsDir, `${meta.name}.png`); savePng(file, meta, body);
  return `saved as ${path.relative(process.cwd(), file)}`;
}

// An image's blob is named by its sha256, so it never changes: it is served to be kept (immutable, its digest as
// its ETag), a module as application/wasm (so the page compiles it as it arrives, and Chrome keeps the compiled code:
// WebAssembly.compileStreaming), and compressed when the browser takes it: brotli (quality 9), else gzip, each made
// once into out/serve-cache/<sha256>.br|.gz. A large file of an image's drive is compressed the same way.
const zcache = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../out/serve-cache'), compressing = new Map();
// (file: a path, or the bytes themselves)
function compressedBlob(file, digest, br) {
  const out = path.join(zcache, `${digest}.${br ? 'br' : 'gz'}`);
  if (fs.existsSync(out)) return Promise.resolve(out);
  if (!compressing.has(out)) compressing.set(out, new Promise((resolve, reject) => {
    fs.mkdirSync(zcache, { recursive: true }); const t0 = Date.now(), size = Buffer.isBuffer(file) || file instanceof Uint8Array ? file.length : fs.statSync(file).size, tmp = `${out}.${process.pid}.part`;
    const z = br ? zlib.createBrotliCompress({ params: { [zlib.constants.BROTLI_PARAM_QUALITY]: 9, [zlib.constants.BROTLI_PARAM_SIZE_HINT]: size } }) : zlib.createGzip({ level: 9 });
    (typeof file === 'string' ? fs.createReadStream(file) : Readable.from([Buffer.from(file.buffer, file.byteOffset, file.length)])).pipe(z).pipe(fs.createWriteStream(tmp)).on('error', reject).on('finish', () => {
      fs.renameSync(tmp, out); console.log(`serve: blob ${digest.slice(0, 12)} compressed (${br ? 'brotli' : 'gzip'}): ${size} -> ${fs.statSync(out).size} bytes in ${((Date.now() - t0) / 1000).toFixed(1)} s`); resolve(out);
    });
  }));
  return compressing.get(out);
}
const compressedBytes = async (data, br) => fs.readFileSync(await compressedBlob(data, crypto.createHash('sha256').update(data).digest('hex'), br));
function serveBlob(req, res, file, head) {
  fs.stat(file, async (err, st) => {
    if (err || !st.isFile()) { res.writeHead(404, head).end(); return; }
    const digest = path.basename(file), magic = Buffer.alloc(4), fd = fs.openSync(file, 'r'); fs.readSync(fd, magic, 0, 4, 0); fs.closeSync(fd);
    const h = { ...head, 'Content-Type': magic.equals(Buffer.from('\0asm', 'latin1')) ? 'application/wasm' : 'application/octet-stream',
      'Cache-Control': 'public, max-age=31536000, immutable', ETag: `"${digest}"`, Vary: 'Accept-Encoding' };
    if (req.headers['if-none-match'] === h.ETag) { res.writeHead(304, h).end(); return; }
    const accept = req.headers['accept-encoding'] || '', br = /\bbr\b/.test(accept), gz = /\bgzip\b/.test(accept);
    let send = file;
    if (st.size >= 65536 && (br || gz)) { try { send = await compressedBlob(file, digest, br); h['Content-Encoding'] = br ? 'br' : 'gzip'; } catch (e) { console.error(`serve: ${e.message}`); } }
    res.writeHead(200, { ...h, 'Content-Length': fs.statSync(send).size });
    if (req.method === 'HEAD') res.end(); else fs.createReadStream(send).pipe(res);
  });
}

const images = new Map(); // n -> the image in extra dir n (null: a plain folder)
const imageOf = (n) => { if (!images.has(n)) images.set(n, isImageDir(extra[n]).then((is) => (is ? openImageDir(extra[n], { wasm: false }) : null))); return images.get(n); };
http.createServer(async (req, res) => {
  let p = decodeURIComponent(new URL(req.url, 'http://x').pathname), base = root;
  const head = { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp', 'Cross-Origin-Resource-Policy': 'same-origin', 'Content-Type': 'text/plain' };
  if (home && p === '/' && (req.method === 'GET' || req.method === 'HEAD')) { res.writeHead(302, { ...head, Location: home }).end(); return; }
  if (req.method === 'POST' && p.startsWith('/capture/')) {
    const parts = []; req.on('data', (d) => parts.push(d));
    req.on('end', async () => {
      const body = Buffer.concat(parts); let reply = 'ok';
      if (p === '/capture/shot') reply = saveShot(JSON.parse(req.headers['x-shot']), body);
      else if (!captureOut) reply = 'not recording';
      else if (p === '/capture/frame') captureFrame(JSON.parse(req.headers['x-frame']), body);
      else if (p === '/capture/audio') audioChunks.push({ ...JSON.parse(req.headers['x-audio']), data: body });
      else if (p === '/capture/mark') marks.push(JSON.parse(body.toString()));
      else if (p === '/capture/end') reply = await captureEnd();
      res.writeHead(200, head).end(reply);
    });
    return;
  }
  if (syncUp && (p === '/sync' || p.startsWith('/sync/'))) {   // (as it is, streamed both ways: a pull may wait long)
    const url = new URL(syncUp.pathname.replace(/\/$/, '') + req.url.slice('/sync'.length), syncUp), headers = { ...req.headers, host: syncUp.host };
    delete headers.origin; delete headers.referer; delete headers.cookie;
    if (process.env.SW_STATE_TOKEN && !headers.authorization) headers.authorization = `Bearer ${process.env.SW_STATE_TOKEN}`;
    const up = (url.protocol === 'https:' ? https : http).request(url, { method: req.method, headers }, (r) => { res.writeHead(r.statusCode, { ...r.headers, ...head, 'Cross-Origin-Resource-Policy': 'cross-origin', 'Content-Type': r.headers['content-type'] || 'application/octet-stream' }); r.pipe(res); });
    up.on('error', (e) => { if (!res.headersSent) res.writeHead(502, head); res.end(`sync: ${e.message}`); });
    req.pipe(up);
    return;
  }
  const st = p.match(/^\/state\/([A-Za-z0-9_.-]{1,64})$/);
  if (st) {
    if (!statesDir) { res.writeHead(404, head).end('the server keeps no states (--states <dir>)'); return; }
    const file = path.join(statesDir, st[1]);
    if (req.method === 'PUT') {
      const parts = []; req.on('data', (d) => parts.push(d));
      req.on('end', () => { fs.mkdirSync(statesDir, { recursive: true }); fs.writeFileSync(file + '.part', Buffer.concat(parts)); for (const x of ['-wal', '-shm']) fs.rmSync(file + x, { force: true }); fs.renameSync(file + '.part', file); console.log(`serve: state ${st[1]} kept (${fs.statSync(file).size} bytes)`); res.writeHead(200, head).end('ok'); });
      return;
    }
    fs.readFile(file, (err, data) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, { ...head, 'Content-Type': 'application/octet-stream', 'Content-Length': data.length }).end(data); });
    return;
  }
  if (p.startsWith('/npm/')) { base = npmDir; p = p.slice(4); }
  const m = p.match(/^\/files\/(\d+)(\/.*)$/); if (m) { base = extra[+m[1]]; p = m[2]; }
  const image = m && /^\/c(\/|$)/.test(p) ? await imageOf(+m[1]).catch((e) => { console.error(`serve: ${e.message}`); return null; }) : null;
  if (image) {
    const d = image.drive, name = p.slice(3), query = new URL(req.url, 'http://x').search;
    if (query === '?stat') { const s = d.stat(name); res.writeHead(s === -1 ? 404 : 200, head).end(s === -1 ? '' : String(s)); return; }
    if (query === '?list') { const l = d.list(name); res.writeHead(l === null ? 404 : 200, head).end(l ?? ''); return; }
    if (query === '?link') { const t = d.link(name); res.writeHead(t === null ? 404 : 200, head).end(t ?? ''); return; }
    if (query === '?exec') { res.writeHead(200, head).end(String(d.exec(name))); return; }
    const data = d.read(name); if (!data) { res.writeHead(404, head).end(); return; }
    // a large file of the drive (a machine's kernel: 13 MB, 2.8 gzipped) compressed when the browser takes it, once
    const enc = data.length >= 65536 ? (/\bbr\b/.test(req.headers['accept-encoding'] || '') ? 'br' : /\bgzip\b/.test(req.headers['accept-encoding'] || '') ? 'gzip' : null) : null;
    const body = enc ? await compressedBytes(data, enc === 'br') : data;
    res.writeHead(200, { ...head, 'Content-Type': types[path.extname(name)] || 'application/octet-stream', 'Content-Length': body.length, ...(enc ? { 'Content-Encoding': enc } : {}) }).end(body);
    return;
  }
  // file names are matched without regard to case, as the app expects of Windows
  let file = path.resolve(base);
  for (const part of path.normalize(p).split(path.sep).filter(Boolean)) {
    let list = []; try { list = fs.readdirSync(file); } catch {}
    file = path.join(file, list.find((f) => f.toLowerCase() === part.toLowerCase()) || part);
  }
  if (!file.startsWith(path.resolve(base))) { res.writeHead(403).end(); return; }
  const query = new URL(req.url, 'http://x').search;
  if (query === '?stat') { fs.stat(file, (err, st) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(String(st.isDirectory() ? -2 : st.size)); }); return; }
  if (query === '?link') { fs.readlink(file, (err, t) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(t); }); return; }
  if (query === '?exec') { fs.stat(file, (err, st) => res.writeHead(200, head).end(err || st.isDirectory() ? '-1' : st.mode & 0o100 ? '1' : '0')); return; }
  if (query === '?list') { fs.readdir(file, { withFileTypes: true }, (err, es) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(es.map((e) => e.name + (e.isDirectory() ? '/' : '') + '\n').join('')); }); return; }
  if (/\/blobs\/sha256\/[0-9a-f]{64}$/.test(file)) { serveBlob(req, res, file, head); return; }
  fs.stat(file, async (err, st) => {
    if (err || !st.isFile()) { res.writeHead(404, head).end(); return; }
    // a large file (the page's AgentFS bundle: 16 MB, 4 brotli) compressed when the browser takes it, once for its
    // path, size and time
    const accept = req.headers['accept-encoding'] || '', enc = st.size >= 65536 ? (/\bbr\b/.test(accept) ? 'br' : /\bgzip\b/.test(accept) ? 'gzip' : null) : null;
    let send = file, h = { ...head, 'Content-Type': types[path.extname(file)] || 'application/octet-stream' };
    if (enc) { try { send = await compressedBlob(file, crypto.createHash('sha256').update(`${file}:${st.size}:${st.mtimeMs}`).digest('hex'), enc === 'br'); h = { ...h, 'Content-Encoding': enc, Vary: 'Accept-Encoding' }; } catch (e) { console.error(`serve: ${e.message}`); } }
    res.writeHead(200, { ...h, 'Content-Length': fs.statSync(send).size });
    if (req.method === 'HEAD') res.end(); else fs.createReadStream(send).pipe(res);
  });
}).listen(+port, '127.0.0.1');
