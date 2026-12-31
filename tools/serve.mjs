// SPDX-License-Identifier: GPL-2.0-or-later
// A static server with the headers shared memory needs (cross-origin isolation).
// node tools/serve.mjs <port> <dir>... [--capture <out.mp4>] [--shots <dir>] [--runs <folder>] [--parent <pid>] — the first dir is the root;
// /files/<n>/ maps to the n-th extra dir. With --capture, the page's presented frames (POST /capture/frame) go to
// ffmpeg at a fixed frame rate by their timestamps (a frame is repeated or dropped so the video runs in real
// time; a frame smaller than 640 wide is doubled; one of another size than the first is dropped), the audio (POST
// /capture/audio, stereo float) is kept beside it, and POST /capture/end writes <out.mp4> with both. With --shots, a frame the page sends under a name (POST /capture/shot: a session's checkpoint)
// is saved as <dir>/<name>.png. With --gpu-capture <dir>, a page's GPU capture (web/gpu/capture.js: POST
// /gpu-capture/begin, /data in order, /end with its capture.json) is written there as gpu.cap and capture.json.
// An extra dir that is an app image (web/image.mjs) is served as it is (index.json, blobs/...), and its C: drive, the
// file layers stacked, below /files/<n>/c/ (with ?stat, ?mtime and ?list as for a folder; a Range is read from the layer).
// A plain file is sent with its type, answers a Range, and is compressed (br or gzip, as the browser asks) when that
// makes it smaller, but not a file of a folder given on the command line (/files/<n>/): it goes no further than this
// machine, and compressing a game's file of 50 MB took 0.8 s before its first byte. A folder's index.html is sent for
// the folder, and <name>.html for <name> when <name> is no file (as the site's assets do: the store's pages). Files named by their hash (below blobs/sha256/ or
// files/sha256/: an image exported by tools/web-export.mjs) are said never to change; the rest are checked each time,
// but a file of a folder given on the command line (/files/<n>/) is not kept by the browser at all (`no-store`):
// it is on this machine's disk already (tests/serve-cache.mjs).
// Such a file that is a WebAssembly module (its first four bytes) is sent as application/wasm.
// /npm/ is out/npm, when the root has none of its own: the page's AgentFS bundle (&state=, web/browser/state.js;
// tools/setup-agentfs.sh page), found from web/browser/ as ../npm/.
// Port 0 is one the system gives. A program that started this one with a channel (tools/run-chrome.mjs) is told the port
// once the server listens there. A port that another program has: said, status 1.
// With --runs <folder>, the debug run of a game in a page (&SW_DEBUG_RUN=1, web/debug/page.js; docs/debug-runs.md) is kept there
// as a collector keeps one (PUT /runs/<run>/...: tools/debug/collect.mjs, with its answers), <folder>/<run>/, which
// tools/debug-run.mjs reads and tools/debug.mjs send sends on. A phone reaches this server through `tailscale serve`.
// The folder is none this server serves: what a page put there would come back as a page of this address. The collector's
// code is loaded only then: a kit (packaging/kit.toml) has this file and none of tools/debug/, and its server takes no runs.
// With --parent, the server ends once that process is gone (tools/run-chrome.mjs's: killed by a timeout, it would
// leave the server holding its port, and a later run given the same PORT would find it taken).
import { isImageDir, openImageDir } from '../web/image.mjs';
import http from 'node:http'; import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { spawn } from 'node:child_process'; import { promisify } from 'node:util';
const argv = process.argv.slice(2);
const ci = argv.indexOf('--capture'); const captureOut = ci >= 0 ? argv.splice(ci, 2)[1] : null;
const si = argv.indexOf('--shots'); const shotsDir = si >= 0 ? argv.splice(si, 2)[1] : null;
const gi = argv.indexOf('--gpu-capture'); const gpuCaptureDir = gi >= 0 ? argv.splice(gi, 2)[1] : null; let gpuCaptureFd = -1;
const ri = argv.indexOf('--runs'); const runsDir = ri >= 0 ? argv.splice(ri, 2)[1] : null;
if (ri >= 0 && !runsDir) { console.error('serve: --runs <folder>'); process.exit(2); }
const pi = argv.indexOf('--parent'); const parent = pi >= 0 ? +argv.splice(pi, 2)[1] : 0;
if (parent) setInterval(() => { try { process.kill(parent, 0); } catch (e) { if (e.code === 'ESRCH') process.exit(0); } }, 1000).unref();
const [port, root, ...extra] = argv;
// --runs: (a folder as the disk has it, also one that is not there yet)
const real = (d) => { let at = path.resolve(d), rest = ''; for (;;) { try { return path.join(fs.realpathSync(at), rest); } catch { if (path.dirname(at) === at) return path.resolve(d); rest = path.join(path.basename(at), rest); at = path.dirname(at); } } };
let takeRun = null;
if (runsDir) {
  const at = real(runsDir), inside = [root, ...extra].filter(Boolean).find((d) => { const rel = path.relative(real(d), at); return !rel.startsWith('..') && !path.isAbsolute(rel); });
  if (inside) { console.error(`serve: --runs ${runsDir} is in ${inside}, which this server serves: a folder outside of it`); process.exit(2); }
  let taker, LAST; try { ({ taker } = await import('./debug/collect.mjs')); ({ LAST } = await import('../web/debug/names.js')); } catch (e) { console.error(`serve: --runs needs tools/debug/ of a checkout (${e.code ?? e.message}): a kit's server takes no runs`); process.exit(2); }
  // (1 MiB free is asked of the disk, not the collector's 1 GiB: a run of a page is small, and this is a developer's own run)
  takeRun = taker({ runs: runsDir, least: 1 << 20, say: (l) => console.error(l), kept: ({ run, name }) => { if (name === LAST) console.log(`debug run: ${path.join(runsDir, run)} has its end: node tools/debug-run.mjs ${path.join(runsDir, run)}`); } });
}
const npmDir = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../out/npm');
const types = { '.html': 'text/html; charset=utf-8', '.js': 'text/javascript', '.mjs': 'text/javascript', '.wasm': 'application/wasm', '.json': 'application/json', '.wgsl': 'text/plain',
  '.css': 'text/css', '.png': 'image/png', '.jpg': 'image/jpeg', '.webp': 'image/webp', '.svg': 'image/svg+xml', '.mp4': 'video/mp4', '.webm': 'video/webm', '.txt': 'text/plain; charset=utf-8', '.md': 'text/plain; charset=utf-8' };
// already compressed: sent as they are
const packed = new Set(['.png', '.jpg', '.webp', '.mp4', '.webm', '.gz', '.br', '.zip', '.7z', '.xz', '.zst']);
// a file's compressed bytes, kept while the file is the same (its path, size and time): Doom's WAD takes about a
// second to compress, once. Up to 1 GB is kept; null when compressing does not make it smaller by 1/16
const packedCache = new Map(); let packedBytes = 0;
const brotli = promisify(zlib.brotliCompress), gzip = promisify(zlib.gzip);
async function compressed(file, st, enc) {
  const key = `${enc}\0${file}\0${st.size}\0${st.mtimeMs}`;
  if (!packedCache.has(key)) packedCache.set(key, fs.promises.readFile(file).then(async (data) => {
    const z = enc === 'br' ? await brotli(data, { params: { [zlib.constants.BROTLI_PARAM_QUALITY]: 5, [zlib.constants.BROTLI_PARAM_SIZE_HINT]: data.length } }) : await gzip(data, { level: 6 });
    if (z.length > data.length - data.length / 16) return null;
    packedBytes += z.length; if (packedBytes > 1 << 30) { packedCache.clear(); packedBytes = 0; }
    return z;
  }));
  return packedCache.get(key);
}
const immutable = (p) => /\/(blobs|files)\/sha256\/[0-9a-f]{64}$/.test(p);
// a plain file, as a web server sends it: a Range, or compressed when the browser takes it and it shrinks
// a file named by its hash has no extension: a WebAssembly module among them (a module of an image, a part of the
// page's builder) is sent as one, by its first four bytes, so that the browser can compile it as it arrives
const WASM = Buffer.from([0x00, 0x61, 0x73, 0x6d]);
async function sniff(file, st) {
  if (st.size < 4) return 'application/octet-stream';
  const fd = await fs.promises.open(file, 'r');
  try { const b = Buffer.alloc(4); await fd.read(b, 0, 4, 0); return b.equals(WASM) ? 'application/wasm' : 'application/octet-stream'; } finally { await fd.close(); }
}
// `given`: a file of a folder given on the command line (/files/<n>/), an app's own files on this machine's disk. The
// browser is told not to keep it (`no-store`): with `no-cache` and no validator it asked for every file again and
// kept a copy all the same, 987 MiB of a game's files in 19 minutes of play. It is sent as it is, not compressed
async function sendFile(req, res, file, st, head, p, given) {
  const type = types[path.extname(file).toLowerCase()] || (immutable(p) ? await sniff(file, st) : 'application/octet-stream');
  const h = { ...head, 'Content-Type': type, 'Accept-Ranges': 'bytes', 'Cache-Control': immutable(p) ? 'public, max-age=31536000, immutable' : given ? 'no-store' : 'no-cache', 'Vary': 'Accept-Encoding' };
  // a file named by its hash: the hash as its validator. Without one a browser keeps no range it was sent, and asked for
  // each piece of a game's archives again (compressed, it is another body, with a validator of its own)
  const tag = immutable(p) ? p.slice(-64) : null; if (tag) h.ETag = `"${tag}"`;
  // (If-Range: a range only of the body it names; the rest of a compressed one is not a range of the file)
  const same = !req.headers['if-range'] || req.headers['if-range'] === h.ETag, range = same && req.headers.range?.match(/^bytes=(\d*)-(\d*)$/);
  if (range && (range[1] || range[2])) {
    let a = range[1] ? +range[1] : Math.max(0, st.size - +range[2]), b = range[1] && range[2] ? Math.min(+range[2], st.size - 1) : st.size - 1;
    if (a >= st.size || a > b) { res.writeHead(416, { ...h, 'Content-Range': `bytes */${st.size}` }).end(); return; }
    res.sent = `${b - a + 1} of ${st.size}`;
    res.writeHead(206, { ...h, 'Content-Range': `bytes ${a}-${b}/${st.size}`, 'Content-Length': b - a + 1 });
    if (req.method === 'HEAD') res.end(); else fs.createReadStream(file, { start: a, end: b }).pipe(res);
    return;
  }
  const accept = req.headers['accept-encoding'] || '', enc = /\bbr\b/.test(accept) ? 'br' : /\bgzip\b/.test(accept) ? 'gzip' : null;
  const z = enc && !given && st.size >= 1024 && !packed.has(path.extname(file).toLowerCase()) ? await compressed(file, st, enc).catch(() => null) : null;
  res.sent = z ? `${z.length} ${enc} (${st.size})` : `${st.size}`;
  if (z) { res.writeHead(200, { ...h, ...(tag ? { ETag: `"${tag}-${enc}"` } : {}), 'Content-Encoding': enc, 'Content-Length': z.length }).end(req.method === 'HEAD' ? undefined : z); return; }
  res.writeHead(200, { ...h, 'Content-Length': st.size });
  if (req.method === 'HEAD') res.end(); else fs.createReadStream(file).pipe(res);
}
const FPS = 35; // Doom's tic rate; other apps get every 35th of a second
let cap = null, audioChunks = [], marks = []; // audio chunks (with their times) may come before the first frame
function captureFrame(meta, body) {
  // a frame cut short (the page stopped while sending it) or arriving after the end is dropped
  if (body.length !== meta.width * meta.height * 4 || cap?.ending) return;
  // a frame of another size than the first (a window resized) is dropped: the video's size is the first frame's
  if (cap && (meta.width !== cap.width || meta.height !== cap.height)) { cap.resized++; return; }
  if (!cap) {
    const tmp = captureOut + '.video.mp4';
    const ff = spawn('ffmpeg', ['-y', '-loglevel', 'error', '-f', 'rawvideo', '-pix_fmt', meta.format.startsWith('bgra') ? 'bgra' : 'rgba', '-s', `${meta.width}x${meta.height}`, '-r', String(FPS), '-i', '-',
      // a small frame (a console's, Doom's 320x200) doubled, its pixels kept sharp; a desktop app's (1280x720 and up) as
      // it is, at the fastest preset: a 1080p frame doubled could not be encoded as fast as it came, and the frames
      // waiting for ffmpeg filled the memory until the write failed (EINVAL)
      ...(meta.width < 640 ? ['-vf', `scale=${meta.width * 2}:${meta.height * 2}:flags=neighbor`] : []), '-c:v', 'libx264', '-pix_fmt', 'yuv420p', '-crf', '18', '-preset', meta.width < 640 ? 'veryfast' : 'ultrafast', tmp], { stdio: ['pipe', 'inherit', 'inherit'] });
    ff.stdin.on('error', (e) => { console.log(`capture: ffmpeg's input: ${e.message}`); });
    cap = { ff, tmp, t0: meta.time, written: 0, last: null, frames: 0, resized: 0, width: meta.width, height: meta.height, done: new Promise((r) => ff.on('close', r)) };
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
  return `${captureOut}: ${cap.frames} frames presented, ${cap.resized ? `${cap.resized} of another size dropped, ` : ''}${cap.written} video frames at ${FPS} fps, ${(audioChunks.reduce((n, c) => n + c.data.length, 0) / 8 / rate).toFixed(1)} s of audio, ${marks.length} marks`;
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

const images = new Map(); // n -> the image in extra dir n (null: a plain folder)
const imageOf = (n) => { if (!images.has(n)) images.set(n, isImageDir(extra[n]).then((is) => (is ? openImageDir(extra[n], { wasm: false }) : null))); return images.get(n); };
const server = http.createServer(async (req, res) => {
  if (process.env.SERVE_LOG) res.on("close", () => console.error(`serve: ${req.method} ${req.url} ${res.statusCode} ${res.sent ?? '-'}${res.writableFinished ? "" : " (not finished)"}`));   // SERVE_LOG=1: each request
  if (takeRun && req.url.startsWith('/runs/')) { takeRun(req, res); return; }
  let p = decodeURIComponent(new URL(req.url, 'http://x').pathname), base = root;
  const head = { 'Cross-Origin-Opener-Policy': 'same-origin', 'Cross-Origin-Embedder-Policy': 'require-corp', 'Cross-Origin-Resource-Policy': 'same-origin', 'Content-Type': 'text/plain' };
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
  if (req.method === 'POST' && p.startsWith('/gpu-capture/')) {
    const parts = []; req.on('data', (d) => parts.push(d));
    req.on('end', () => {
      let reply = 'ok';
      if (!gpuCaptureDir) reply = 'not written (the server has no --gpu-capture folder)';
      else if (p === '/gpu-capture/begin') { fs.mkdirSync(gpuCaptureDir, { recursive: true }); if (gpuCaptureFd >= 0) fs.closeSync(gpuCaptureFd); gpuCaptureFd = fs.openSync(path.join(gpuCaptureDir, 'gpu.cap'), 'w'); }
      else if (gpuCaptureFd < 0) reply = 'not written (no capture begun)';
      else if (p === '/gpu-capture/data') fs.writeSync(gpuCaptureFd, Buffer.concat(parts));
      else if (p === '/gpu-capture/end') { fs.closeSync(gpuCaptureFd); gpuCaptureFd = -1; fs.writeFileSync(path.join(gpuCaptureDir, 'capture.json'), Buffer.concat(parts)); reply = `written to ${path.relative(process.cwd(), gpuCaptureDir)} (node tools/gpu-replay.mjs ${path.relative(process.cwd(), gpuCaptureDir)})`; }
      res.writeHead(200, head).end(reply);
    });
    return;
  }
  const m = p.match(/^\/files\/(\d+)(\/.*)$/); if (m) { base = extra[+m[1]]; p = m[2]; }
  if (p.startsWith('/npm/') && !fs.existsSync(path.join(root, 'npm'))) { base = npmDir; p = p.slice(4); }
  const image = m && /^\/c(\/|$)/.test(p) ? await imageOf(+m[1]).catch((e) => { console.error(`serve: ${e.message}`); return null; }) : null;
  if (image) {
    const d = image.drive, name = p.slice(3), query = new URL(req.url, 'http://x').search;
    if (query === '?stat') { const s = d.stat(name); res.writeHead(s === -1 ? 404 : 200, head).end(s === -1 ? '' : String(s)); return; }
    if (query === '?mtime') { const t = d.mtime(name); res.writeHead(t === -1 ? 404 : 200, head).end(t === -1 ? '' : String(t)); return; }
    if (query === '?list') { const l = d.list(name); res.writeHead(l === null ? 404 : 200, head).end(l ?? ''); return; }
    if (query === '?link') { const t = d.link(name); res.writeHead(t === null ? 404 : 200, head).end(t ?? ''); return; }
    if (query === '?exec') { res.writeHead(200, head).end(String(d.exec(name))); return; }
    // a Range is read from the layer as asked: a big file is read a piece at a time. A file's bytes
    // are streamed from the layer's blob, not held: a game's movie is 400 MB
    const size = d.stat(name), type = { ...head, 'Content-Type': types[path.extname(name)] || 'application/octet-stream', 'Accept-Ranges': 'bytes' };
    const n = size >= 0 ? d.node(name) : null;
    if (!n || n.dir) { res.writeHead(404, head).end(); return; }
    const send = (status, h, a, b) => {
      res.writeHead(status, { ...type, ...h, 'Content-Length': b - a + 1 });
      if (req.method === 'HEAD' || b < a) { res.end(); return; }
      fs.createReadStream(n.file, { start: n.offset + a, end: n.offset + b }).on('error', () => res.destroy()).pipe(res);
    };
    const range = req.headers.range?.match(/^bytes=(\d*)-(\d*)$/);
    if (range && (range[1] || range[2])) {
      const a = range[1] ? +range[1] : Math.max(0, size - +range[2]), b = range[1] && range[2] ? Math.min(+range[2], size - 1) : size - 1;
      if (a >= size || a > b) { res.writeHead(416, { ...type, 'Content-Range': `bytes */${size}` }).end(); return; }
      res.sent = `${b - a + 1} of ${size}`; send(206, { 'Content-Range': `bytes ${a}-${b}/${size}` }, a, b);
      return;
    }
    res.sent = `${size}`; send(200, {}, 0, size - 1);
    return;
  }
  // file names are matched without regard to case, as the app expects of Windows (when the name as written is not there)
  let file = path.join(path.resolve(base), path.normalize('/' + p));
  if (!fs.existsSync(file)) {
    file = path.resolve(base);
    for (const part of path.normalize(p).split(path.sep).filter(Boolean)) {
      let list = []; try { list = fs.readdirSync(file); } catch {}
      file = path.join(file, list.find((f) => f.toLowerCase() === part.toLowerCase()) || part);
    }
  }
  if (!file.startsWith(path.resolve(base))) { res.writeHead(403).end(); return; }
  const query = new URL(req.url, 'http://x').search;
  if (query === '?stat') { fs.stat(file, (err, st) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(String(st.isDirectory() ? -2 : st.size)); }); return; }
  if (query === '?mtime') { fs.stat(file, (err, st) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(String(st.isDirectory() ? 0 : Math.max(0, Math.floor(st.mtimeMs / 1000)))); }); return; }
  if (query === '?link') { fs.readlink(file, (err, t) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(t); }); return; }
  if (query === '?exec') { fs.stat(file, (err, st) => res.writeHead(200, head).end(err || st.isDirectory() ? '-1' : st.mode & 0o100 ? '1' : '0')); return; }
  if (query === '?list') { fs.readdir(file, { withFileTypes: true }, (err, es) => { if (err) res.writeHead(404, head).end(); else res.writeHead(200, head).end(es.map((e) => e.name + (e.isDirectory() ? '/' : '') + '\n').join('')); }); return; }
  fs.stat(file, (err, st) => {
    // a page by its name without .html, as the site's assets answer it (the store's pages: /check is check.html)
    if ((err || st.isDirectory()) && !p.endsWith('/') && fs.existsSync(file + '.html')) { file += '.html'; try { st = fs.statSync(file); err = null; } catch (e) { err = e; } }
    if (!err && st.isDirectory()) {   // a folder: its index.html (a name without its last / is sent there first)
      if (!p.endsWith('/')) { res.writeHead(301, { ...head, Location: new URL(req.url, 'http://x').pathname + '/' + query }).end(); return; }
      file = path.join(file, 'index.html'); try { st = fs.statSync(file); } catch (e) { err = e; }
    }
    if (err || !st.isFile()) { res.writeHead(404, head).end(); return; }
    sendFile(req, res, file, st, head, p, !!m).catch((e) => { console.error(`serve: ${e.message}`); res.destroy(); });
  });
});
server.once('error', (e) => { console.error(`serve: port ${port}: ${e.code === 'EADDRINUSE' ? 'another program has it' : e.message}`); process.exit(1); });
server.listen(+port, '127.0.0.1', () => { server.removeAllListeners('error'); process.send?.({ port: server.address().port }); });
