// SPDX-License-Identifier: GPL-2.0-or-later
// An app image as plain files for a web server, and the page that runs it (docs/spec/image.md#an-image-over-http):
//   node tools/web-export.mjs <out> [--version <v>] [--no-player] [--state] [<image dir>...]
// writes, below <out>,
//   images/<app>/<v>/index.json           the image's index
//   images/<app>/<v>/blobs/sha256/<d>     the manifest, the config and the modules (not the file layers)
//   images/<app>/<v>/drive.json           the file layers stacked: every entry, a file by its sha256 (and a large
//                                         file's pieces by theirs)
//   files/sha256/<hex>                    every file of every drive, once
//   play/<v>/                             the page (web/: what the browser loads of it), which runs ?app=<app>
//   play/<v>/builder/                     the builder in a page (web/builder/), which reads ../builder.json and the
//                                         blobs it names (tools/builder-bundle.sh writes them; a release publishes them)
//   play/<v>/npm/agentfs-browser.js       with --state: what the page's &state= needs (tools/setup-agentfs.sh page,
//                                         16 MB). Without it, a page asked for &state= says `no-state` and runs as
//                                         without
// <v> is pisco's version (crates/pisco/Cargo.toml) unless --version says another: a page runs the images of its own
// version. Every blob is checked against its digest as it is read. Files already in <out> are not written again (they
// are named by their hash), so several images, and several runs, share one tree; the same image gives the same bytes.
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto';
import { openImageDir, manifestOf, blobPath, driveIndex, LARGE_FILE, PIECE, MEDIA } from '../web/image.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
const argv = process.argv.slice(2);
const flag = (name) => { const i = argv.indexOf(name); return i >= 0 ? argv.splice(i, 2)[1] : null; };
const version = flag('--version') || fs.readFileSync(path.join(root, 'crates/pisco/Cargo.toml'), 'utf8').match(/^version\s*=\s*"([^"]+)"/m)[1];
const np = argv.indexOf('--no-player'); const player = np < 0; if (np >= 0) argv.splice(np, 1);
const si = argv.indexOf('--state'); const state = si >= 0; if (state) argv.splice(si, 1);
const [out, ...images] = argv;
if (!out || argv.some((a) => a.startsWith('--'))) { console.error('usage: node tools/web-export.mjs <out> [--version <v>] [--no-player] [--state] [<image dir>...]'); process.exit(2); }
if (!/^[0-9A-Za-z][0-9A-Za-z.+-]*$/.test(version)) { console.error(`web-export: ${version} is not a version`); process.exit(2); }

// a file written whole or not at all (a reader never sees half of one)
const write = (file, data) => { fs.mkdirSync(path.dirname(file), { recursive: true }); const tmp = `${file}.${process.pid}.tmp`; fs.writeFileSync(tmp, data); fs.renameSync(tmp, file); };
const sha = (data) => crypto.createHash('sha256').update(data).digest('hex');

for (const dir of images) {
  const image = await openImageDir(dir, { wasm: false });   // (checks the manifest, the config and the layers)
  const name = image.config.name, at = path.join(out, 'images', name, version);
  if (!/^[a-z0-9][a-z0-9._-]*$/.test(name)) throw new Error(`web-export: ${name} is not an app's name`);
  // the documents and the modules, checked as they are copied
  const desc = manifestOf(JSON.parse(fs.readFileSync(path.join(dir, 'index.json'), 'utf8')));
  const blobs = [desc.digest, image.manifest.config.digest, ...image.manifest.layers.filter((l) => l.mediaType === MEDIA.module).map((l) => l.digest)];
  for (const d of new Set(blobs)) {
    const data = fs.readFileSync(path.join(dir, blobPath(d)));
    if (`sha256:${sha(data)}` !== d) throw new Error(`web-export: ${dir}: blob ${d} does not have that digest`);
    const file = path.join(at, blobPath(d)); if (!fs.existsSync(file)) write(file, data);
  }
  // the drive: each file once, by its hash. A file is read from its layer a piece (a MiB) at a time, hashed (and a
  // large one's pieces) and written as it goes: a layer of gigabytes, or a file of 400 MB, is never held whole
  let files = 0, bytes = 0, fresh = 0;
  const seen = new Map();   // node -> { sha256, pieces }
  const copy = (node) => {
    if (seen.has(node)) return seen.get(node);
    const tmp = path.join(out, 'files/sha256', `.${process.pid}.tmp`); fs.mkdirSync(path.dirname(tmp), { recursive: true });
    const fd = fs.openSync(tmp, 'w'), whole = crypto.createHash('sha256'), pieces = [];
    for (let at = 0; at < node.size; at += PIECE) {
      const b = node.read(node.offset + at, Math.min(PIECE, node.size - at));
      whole.update(b); if (node.size > LARGE_FILE) pieces.push(sha(b));
      fs.writeSync(fd, b);
    }
    fs.closeSync(fd);
    const h = whole.digest('hex'), file = path.join(out, 'files/sha256', h);
    files++; bytes += node.size;
    if (fs.existsSync(file)) fs.rmSync(tmp); else { fs.renameSync(tmp, file); fresh++; }
    const r = { sha256: h, pieces }; seen.set(node, r); return r;
  };
  const drive = driveIndex(image.drive, (node) => copy(node).sha256, (node) => copy(node).pieces);
  write(path.join(at, 'drive.json'), JSON.stringify(drive));
  // the index last: an image is there once its index is
  write(path.join(at, 'index.json'), fs.readFileSync(path.join(dir, 'index.json')));
  console.log(`${name}: images/${name}/${version}/, ${drive.entries.length} entries, ${files} files (${(bytes / 1e6).toFixed(1)} MB, ${fresh} new to files/sha256/)`);
}

// ---- the page: web/browser/ and what its modules import, below play/<v>/; index.html at its top runs ?app=<app> ----
if (player) {
  const web = path.join(root, 'web'), dest = path.join(out, 'play', version), seen = new Set();
  const take = (rel) => {
    if (seen.has(rel)) return; seen.add(rel);
    const text = fs.readFileSync(path.join(web, rel));
    write(path.join(dest, rel), text);
    if (!/\.m?js$/.test(rel)) return;
    for (const m of text.toString().matchAll(/(?:\bfrom\s*|\bimport\s*\(\s*)['"](\.{1,2}\/[^'"]+)['"]/g)) take(path.posix.normalize(path.posix.join(path.posix.dirname(rel), m[1])));
  };
  for (const f of fs.readdirSync(path.join(web, 'browser')).sort()) take(`browser/${f}`);
  // the builder in a page (docs/building-in-the-page.md), beside the builder.json a release publishes: every file of
  // web/builder/ (its workers are not imports) but node.mjs, which is Node's
  for (const f of fs.readdirSync(path.join(web, 'builder')).sort()) if (f !== 'node.mjs') take(`builder/${f}`);
  // others' code goes with its licence: the LICENSE* files of each third_party/<name>/ a page takes from
  for (const dir of new Set([...seen].map((rel) => /^third_party\/[^/]+\//.exec(rel)?.[0]).filter(Boolean)))
    for (const f of fs.readdirSync(path.join(web, dir)).sort()) if (/^(LICEN[CS]E|COPYING)/i.test(f)) take(`${dir}${f}`);
  // play/<v>/index.html: the page's own, its paths from one folder up, and the version it runs images of
  const html = fs.readFileSync(path.join(web, 'browser/index.html'), 'utf8')
    .replace(/(<script[^>]*\bsrc=")(?!\w+:|\/)/g, '$1browser/').replace(/(<link[^>]*\bhref=")(?!\w+:|\/)/g, '$1browser/')
    .replace('<meta charset="utf-8">', `<meta charset="utf-8">\n<meta name="pisco-version" content="${version}">`);
  write(path.join(dest, 'index.html'), html);
  if (state) {
    const b = path.join(root, 'out/npm/agentfs-browser.js');
    if (!fs.existsSync(b)) { console.error('web-export: --state needs out/npm/agentfs-browser.js (tools/setup-agentfs.sh page)'); process.exit(1); }
    write(path.join(dest, 'npm/agentfs-browser.js'), fs.readFileSync(b));
  }
  console.log(`page: play/${version}/, ${seen.size + 1} files${state ? ', and npm/agentfs-browser.js' : ''}`);
}
