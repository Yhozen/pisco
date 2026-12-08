// SPDX-License-Identifier: GPL-2.0-or-later
// tools/measure.mjs: what tools/publish.sh measures of an image it publishes, for the catalogue
// (docs/spec/catalogue.md#what-a-release-measures):
//   node tools/measure.mjs run <times.json> <log> [--first <regex>] [--cast <file>] [--how <text>] -- <command...>
//       runs the command (its output into <log>, both streams), and writes when its first line came (its output's
//       first bytes, or the first line that matches <regex>) and when it ended, in seconds from its start;
//       --cast: its output as an asciicast (v2), with the times it came at; --how: what was run, said in
//       the measurement. Exits as the command did
//   node tools/measure.mjs download <image>
//       what a page fetches of the image, as JSON: what tools/web-export.mjs writes of it (every file of its drive once,
//       by sha256; its modules and documents), in bytes, and gzip-compressed (each file as a server sends it:
//       compressed when that makes it smaller)
//   node tools/measure.mjs machine
//       the machine it runs on, named as JSON: its processor, how many cores, its system and memory
//   node tools/measure.mjs record <app> <version> <image> <times.json> <out site dir> [--poster <file>] [--recording <file>]
//       writes <site>/measured/<app>/<version>.json (the measurements, the machine, the date) and copies the media
//       into <site>/media/<app>/<version>/ (poster.<ext>, recording.<ext>)
import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import zlib from 'node:zlib'; import crypto from 'node:crypto'; import { spawn } from 'node:child_process';
import { openImageDir, driveIndex, pieceHashes, manifestOf, blobPath, MEDIA } from '../web/image.mjs';

// What a click fetches: what tools/web-export.mjs writes of the image (docs/spec/image.md#an-image-over-http), the
// page itself apart: the drive's files once each (by sha256, as files/sha256/<hex>), its documents (index.json,
// drive.json, the manifest, the config) and its modules
export async function download(dir) {
  const image = await openImageDir(dir, { wasm: false });
  const sha = (b) => crypto.createHash('sha256').update(b).digest('hex');
  const once = new Map();
  const drive = driveIndex(image.drive, (node) => { const b = Buffer.from(node.read(node.offset, node.size)), h = sha(b); once.set(h, b); return h; },
    (node) => pieceHashes(node.read(node.offset, node.size), sha));
  const gz = (b) => Math.min(b.length, zlib.gzipSync(b, { level: 6 }).length);
  let files = 0, fileGzip = 0; for (const b of once.values()) { files += b.length; fileGzip += gz(b); }
  const desc = manifestOf(JSON.parse(fs.readFileSync(path.join(dir, 'index.json'), 'utf8')));
  const blob = (d) => fs.readFileSync(path.join(dir, blobPath(d)));
  const modules = image.manifest.layers.filter((l) => l.mediaType === MEDIA.module).map((l) => blob(l.digest));
  const docs = [fs.readFileSync(path.join(dir, 'index.json')), Buffer.from(JSON.stringify(drive)), blob(desc.digest), blob(image.manifest.config.digest)];
  const mods = modules.reduce((n, b) => n + b.length, 0), modsGzip = modules.reduce((n, b) => n + gz(b), 0);
  const docBytes = docs.reduce((n, b) => n + b.length, 0), docGzip = docs.reduce((n, b) => n + gz(b), 0);
  return { bytes: files + mods + docBytes, gzip: fileGzip + modsGzip + docGzip, files: once.size, file_bytes: files, module_bytes: mods };
}

export function machine() {
  const cpus = os.cpus();
  return { cpu: cpus[0]?.model.replace(/\s+/g, ' ').trim() ?? 'unknown', cores: cpus.length, os: `${os.type()} ${os.release()} ${os.arch()}`, memory_gb: Math.round(os.totalmem() / 2 ** 30), node: process.version };
}

// The command writes into <log> itself (both streams, as `> log 2>&1`), never into a pipe of ours: the Node host
// writes with writeSync, which fails (EAGAIN) on a full non-blocking pipe. What it wrote is read back as the file grows.
function run(times, log, first, cast, how, cmd) {
  const fd = fs.openSync(log, 'w'), t0 = process.hrtime.bigint(), now = () => Number(process.hrtime.bigint() - t0) / 1e9;
  const events = []; let tFirst = null, pending = '', at = 0;
  const child = spawn(cmd[0], cmd.slice(1), { stdio: ['ignore', fd, fd] });
  const read = fs.openSync(log, 'r');
  const poll = () => {
    const size = fs.fstatSync(read).size; if (size <= at) return;
    const b = Buffer.alloc(size - at); fs.readSync(read, b, 0, b.length, at); at = size;
    const t = now(), text = b.toString('utf8'); events.push([+t.toFixed(3), 'o', text]);
    if (tFirst === null) { if (!first) tFirst = t; else { pending += text; const lines = pending.split('\n'); pending = lines.pop(); if (lines.some((l) => first.test(l))) tFirst = t; } }
  };
  const timer = setInterval(poll, 10);
  child.on('close', (code, signal) => {
    const tEnd = now(); clearInterval(timer); poll(); fs.closeSync(read); fs.closeSync(fd);
    fs.writeFileSync(times, JSON.stringify({ how, first_seconds: tFirst === null ? null : +tFirst.toFixed(3), end_seconds: +tEnd.toFixed(3), exit: code ?? signal }) + '\n');
    if (cast) {
      const [w, h] = (process.env.SW_TTY ?? '100x30').split('x').map(Number);
      fs.writeFileSync(cast, [JSON.stringify({ version: 2, width: w || 100, height: h || 30, env: { TERM: 'xterm-256color' } }), ...events.map((e) => JSON.stringify(e))].join('\n') + '\n');
    }
    process.exit(code ?? 1);
  });
}

async function record(app, version, image, times, site, poster, recording) {
  const m = JSON.parse(fs.readFileSync(times, 'utf8'));
  const media = {}, dir = path.join(site, 'media', app, version);
  for (const [k, f] of [['poster', poster], ['recording', recording]]) {
    if (!f) continue; if (!fs.existsSync(f)) { console.error(`tools/measure.mjs: ${app}: no ${k} (${f}): left out`); continue; }
    fs.mkdirSync(dir, { recursive: true }); const name = `${k}${path.extname(f)}`; fs.copyFileSync(f, path.join(dir, name)); media[k] = `/media/${app}/${version}/${name}`;
  }
  const index = JSON.parse(fs.readFileSync(path.join(image, 'index.json'), 'utf8'));
  const out = {
    schema: 1, app, pisco: version, image: index.manifests[0].digest, date: new Date().toISOString().slice(0, 10), machine: machine(),
    host: 'node (pisco run)', how: m.how ?? null, first_seconds: m.first_seconds, end_seconds: m.end_seconds,
    download: await download(image), media,
  };
  fs.mkdirSync(path.join(site, 'measured', app), { recursive: true });
  fs.writeFileSync(path.join(site, 'measured', app, `${version}.json`), JSON.stringify(out, null, 1) + '\n');
  return out;
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const [cmd, ...a] = process.argv.slice(2); const opt = (k) => { const i = a.indexOf(k); return i < 0 ? null : a.splice(i, 2)[1]; };
  if (cmd === 'run') {
    const dd = a.indexOf('--'); if (dd < 0) { console.error('tools/measure.mjs run: -- <command> is missing'); process.exit(2); }
    const command = a.splice(dd).slice(1), first = opt('--first'), cast = opt('--cast'), how = opt('--how');
    run(a[0], a[1], first ? new RegExp(first) : null, cast, how, command);
  } else if (cmd === 'download') console.log(JSON.stringify(await download(a[0])));
  else if (cmd === 'machine') console.log(JSON.stringify(machine()));
  else if (cmd === 'record') { const poster = opt('--poster'), recording = opt('--recording'); console.log(JSON.stringify(await record(a[0], a[1], a[2], a[3], a[4], poster, recording))); }
  else { console.error(fs.readFileSync(new URL(import.meta.url), 'utf8').split('\n').slice(1, 19).map((l) => l.replace(/^\/\/ ?/, '')).join('\n')); process.exit(2); }
}
