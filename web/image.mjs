// SPDX-License-Identifier: GPL-2.0-or-later
// App images (docs/images.md), as every host reads them: web/run-node.mjs, the browser's page and workers
// (web/browser/main.js, worker.js) and tools/serve.mjs. An image is an OCI image layout (oci-layout, index.json,
// blobs/sha256/...): one manifest, a config (the app's exe, display, CPU, DLL choices, registry) and in order the
// file layers (tar: the base's, the libraries', the game's) and the module (app.wasm).
// The file layers stacked make the app's C: drive, the lower layers of its file system (rt/vfs.c): a later layer's
// file replaces an earlier one's, a ".wh.<name>" entry removes <name>. The app's own writes stay above them, kept
// by the host (SW_SAVES in Node, OPFS in the browser). Names are matched without regard to case, as on Windows.
// Nothing here needs Node; openImageDir (Node only) imports node:fs when it is called.
export const MEDIA = {
  manifest: 'application/vnd.oci.image.manifest.v1+json',
  artifact: 'application/vnd.pisco.app.v1',
  config: 'application/vnd.pisco.app.config.v1+json',
  layer: 'application/vnd.pisco.layer.v1.tar',
  module: 'application/vnd.pisco.module.v1.wasm',
};
const ROLE = 'org.pisco.layer.role';
// the systems whose drive tells case apart and has links and modes (docs/spec/image.md#files)
export const CASE_SENSITIVE = new Set(['linux', 'ps5']);
const utf8 = new TextDecoder();

// an app's arguments written as one text (the page's ?args=): words between spaces; "two words" are one, and \" is a quote itself.
// Backslashes before a quote count as Windows programs count them: two are one, and the quote is a quote's end or start
export function words(text) {
  const out = []; let w = null, quoted = false;
  for (let i = 0; i < text.length; i++) {
    let n = 0; while (text[i + n] === '\\') n++;
    if (n && text[i + n] === '"') { w = (w ?? '') + '\\'.repeat(n >> 1) + (n & 1 ? '"' : ''); i += n - 1 + (n & 1); }
    else if (text[i] === '"') { quoted = !quoted; w ??= ''; }
    else if (text[i] === ' ' && !quoted) { if (w !== null) out.push(w); w = null; }
    else w = (w ?? '') + text[i];
  }
  if (w !== null) out.push(w);
  return out;
}
// ... and a list of them as that text
export const asText = (list) => list.map((a) => { const t = String(a).replace(/(\\*)"/g, '$1$1\\"'); return t === '' || t.includes(' ') ? `"${t.replace(/\\+$/, '$&$&')}"` : t; }).join(' ');

// ---- the documents ----
// index.json -> the manifest's descriptor (the first, or the one named `ref`)
export function manifestOf(index, ref) {
  const m = index.manifests?.find((d) => !ref || d.annotations?.['org.opencontainers.image.ref.name'] === ref);
  if (!m) throw new Error(`image: no manifest${ref ? ` named ${ref}` : ''} in index.json`);
  return m;
}
export function checkManifest(manifest) {
  if (manifest.artifactType !== MEDIA.artifact) throw new Error(`image: not a pisco app (artifactType ${manifest.artifactType})${manifest.artifactType === 'application/vnd.pisco.title.v1' ? ': an image of an older pisco, build it again' : ''}`);
  const layers = manifest.layers.filter((l) => l.mediaType === MEDIA.layer), module = manifest.layers.find((l) => l.mediaType === MEDIA.module);
  if (!module) throw new Error('image: no module (app.wasm) among its layers');
  return { layers, module, roles: layers.map((l) => l.annotations?.[ROLE] || 'layer') };
}
// The host interface this host gives modules (docs/spec/host.md), and the config's schema it reads
export const ABI = 'pisco.host/0';
export function checkConfig(config) {
  if (config.schema !== 1) throw new Error(`image: its config is of schema ${config.schema}: this host reads schema 1 (docs/spec/image.md)`);
  if (config.abi !== ABI) throw new Error(`image: built for the host interface ${config.abi}: this host gives ${ABI} (docs/spec/host.md)`);
  // (the lifted Linux and Android: images someone still has)
  if (config.os === 'microvm') throw new Error(`image: ${config.base} was removed (docs/folded.md#microvm-removed): pisco 0.4.0 is the last that runs it`);
  return config;
}
export const blobPath = (digest) => `blobs/sha256/${digest.replace(/^sha256:/, '')}`;

// What a host needs to start the app: the exe and its folder on the drive ('C:\Program Files\X\x.exe' ->
// 'Program Files/X/x.exe', 'Program Files/X'; a Linux or PS5 app's '/usr/bin/x' -> 'usr/bin/x', 'usr/bin', a React Native
// app's bundle '/assets/index.android.bundle' -> 'assets/index.android.bundle', 'assets'), its arguments,
// and the runtime's settings the image makes: SW_REGISTRY, the registry values rt/windows-x86/advapi32.c reads
// ("<key>\t<name>\tdword|sz\t<value>" a line); for a Linux app SW_EXE, its path from the root, which tells the
// runtime that its root is the image's drive (rt/linux-x64/fs.c); for a Windows app SW_EXE, its exe's path on C:
// (`run.exe`), the folder the title's folder is also reached by and its modules' paths (rt/vfs.c); for a DOS app the
// same, and SW_BLASTER, its sound card (`run.blaster`: rt/dos/sb.c), and SW_DOS_ENV,
// variables of its environment (`run.env`: rt/dos/start.c)
export function settings(config) {
  const linux = config.os === 'linux';
  const exe = linux || config.os === 'ps5' || config.os === 'react-native' ? config.run.exe.split('/').filter(Boolean).join('/') : config.run.exe.replace(/^[cC]:\\/, '').split('\\').filter(Boolean).join('/');
  const folder = exe.includes('/') ? exe.slice(0, exe.lastIndexOf('/')) : '';
  const env = {};
  const reg = (config.registry || []).map((v) => `${v.key}\t${v.name}\t${v.type}\t${v.value}`);
  if (reg.length) env.SW_REGISTRY = reg.join('\n');
  if (linux) env.SW_EXE = `/${exe}`;
  if ((config.os === 'windows' || config.os === 'dotnet' || config.os === 'dos') && /^[cC]:\\/.test(config.run.exe)) env.SW_EXE = config.run.exe;
  const vars = Object.entries(config.run.env || {});   // (a DOS app's run.env: rt/dos/start.c)
  if (vars.length) env.SW_DOS_ENV = vars.map(([k, v]) => `${k}=${v}`).join('\n');
  if (config.run.cwd) env.SW_CWD = config.run.cwd;   // (the recipe's [run] cwd; else the runtime's C:\title)
  if (config.run.blaster) env.SW_BLASTER = config.run.blaster;
  // (text: a Linux app has no screen of its own, what it shows is what it prints.
  // draws: it needs WebGPU. A Windows app draws when it has a display (a console program does not); the consoles'
  // and the PS5's apps always draw, with no display of their own: docs/player.md)
  const draws = linux ? false : config.os === 'windows' ? !!config.run.display : true;
  // (pool: the workers the page starts ahead of time for the app's threads. A React Native app's runtime starts none
  // (Hermes without its concurrent collector), and 32 workers starting beside it on 4 cores put its first frame
  // 0.45 s later in Chrome; .NET's has one thread too)
  const pool = config.os === 'react-native' || config.os === 'dotnet' ? 2 : undefined;
  // (pipelines: the recipe's [shaders] pipeline_wait, the GPU back end's policy unless the page's &pipelines= says
  // another: web/gpu/pipelines.js)
  const pipelines = config.run.pipeline_wait == null ? null : String(config.run.pipeline_wait);
  // (steamApp: the app a host asks the local Steam client about when the app does, docs/spec/host.md#steam)
  const steamApp = config.run.steam_app ?? 0;
  return { name: config.name, steamApp, text: linux, draws, exe, folder, exeName: exe.slice(folder.length ? folder.length + 1 : 0), args: config.run.args || [], starts: config.run.starts || [], display: config.run.display || null, env, pool, pipelines };
}
// One of an image's other starts (docs/spec/recipe.md#starts) by its id, for a browser with these WebGPU features: { args }, or { why }
// when there is no such start, or the browser lacks what it needs
export function startOf(settings, id, features) {
  const s = settings.starts.find((x) => x.id === id); if (!s) return { why: `${settings.name} has no start "${id}"${settings.starts.length ? ` (it has ${settings.starts.map((x) => x.id).join(', ')})` : ''}` };
  const lacks = (s.needs || []).filter((f) => !features?.has(f)); return lacks.length ? { why: `${s.title}: this browser or its graphics card lacks ${lacks.join(', ')}` } : { args: s.args };
}
// A name the runtime asks its host for (rt/vfs.c): "c:/<path>" is on the drive, anything else is in the app's folder
export function driveName(name, folder) {
  if (/^c:(\/|$)/i.test(name)) return name.slice(3);
  return folder ? (name ? `${folder}/${name}` : folder) : name;
}

// ---- a Windows app's folder on this machine whose exe lies below its root ('G1R/Binaries/Win64/x.exe'), run without an
// image (SW_ROOT in Node and tools/run-chrome.mjs, the page's &root=): the drive an image would give it ----
// The root is a folder of C: (`C:\Game`, or what SW_EXE, the exe's path there, says is above the exe), and the exe's
// folder is the app's folder, as in an image. `exe`: its path below the root, `/` between names. What comes back: that
// folder, the root's place on the drive, and the runtime's settings: SW_EXE (the module's path) and SW_CWD (the current
// folder at the start: the exe's, as Windows' shell starts a program, so `..` leads from there)
export function rootedApp(exe, given) {
  const back = exe.split('/').filter(Boolean).join('\\'), at = given ?? `C:\\Game\\${back}`;
  if (!/^c:\\/i.test(at) || !at.toLowerCase().endsWith(`\\${back.toLowerCase()}`)) throw new Error(`SW_EXE=${given}: not a path on C: that ends in ${back}, the exe's place below the root`);
  const place = at.slice(3, Math.max(3, at.length - back.length - 1)).split('\\').filter(Boolean), up = at.slice(0, at.lastIndexOf('\\'));
  return { folder: exe.split('/').filter(Boolean).slice(0, -1).join('/'), place, env: { SW_EXE: at, SW_CWD: up.length === 2 ? `${up}\\` : up } };
}
// Where a name the runtime asks for is: `path` below the root; or, for a folder of the drive above the root, `holds`, the
// one folder in it (C:\ holds WINDOWS too, when the root has one: the system's DLLs lifted with the app are read from
// WINDOWS/system32 below the root). null: nowhere
export function rootedName(name, { folder, place }) {
  if (!/^c:(\/|$)/i.test(name)) return { path: driveName(name, folder) };
  const parts = name.slice(3).split('/').filter(Boolean), same = parts.findIndex((p, i) => p.toLowerCase() !== place[i]?.toLowerCase());
  if (same < 0 && parts.length < place.length) return { holds: place[parts.length], top: !parts.length };
  if (same < 0 || same >= place.length) return { path: parts.slice(place.length).join('/') };
  return same === 0 && parts[0].toLowerCase() === 'windows' ? { path: parts.join('/') } : null;
}
// Whether these first bytes (4 KiB) of a file are a Windows program's, and not a DOS one's
export function isWindowsExe(b) {
  if (b.length < 64 || b[0] !== 0x4D || b[1] !== 0x5A) return false;
  const pe = new DataView(b.buffer, b.byteOffset, b.length).getUint32(60, true);
  return pe + 4 <= b.length && b[pe] === 0x50 && b[pe + 1] === 0x45 && !b[pe + 2] && !b[pe + 3];
}

// ---- tar ----
// The entries of a tar: read(offset, length) -> Uint8Array. Plain ustar, with pax and GNU long names; a file's
// executable bit and a symbolic link's target (a Linux drive's: docs/spec/image.md#files), and a file's time (mtime,
// seconds since 1970: a zip's files have one, other files 0).
export function parseTar(read, size) {
  const out = []; let at = 0, long = null, longLink = null, longTime = null;
  const field = (h, a, n) => { const s = h.subarray(a, a + n); const z = s.indexOf(0); return utf8.decode(z < 0 ? s : s.subarray(0, z)); };
  while (at + 512 <= size) {
    const h = read(at, 512);
    if (h.every((b) => b === 0)) break;
    const len = parseInt(field(h, 124, 12).trim() || '0', 8), kind = String.fromCharCode(h[156] || 48);
    let name = field(h, 0, 100); const prefix = field(h, 345, 155); if (prefix) name = `${prefix}/${name}`;
    const body = at + 512;
    if (kind === 'x') { const rec = utf8.decode(read(body, len)); const m = rec.match(/^\d+ path=(.*)$/m); long = m ? m[1] : null; const l = rec.match(/^\d+ linkpath=(.*)$/m); longLink = l ? l[1] : null; const t = rec.match(/^\d+ mtime=(\d+)/m); longTime = t ? +t[1] : null; }
    else if (kind === 'L') long = utf8.decode(read(body, len)).replace(/\0.*$/s, '');
    else {
      if (long !== null) { name = long; long = null; }
      const mode = parseInt(field(h, 100, 8).trim() || '0', 8), mtime = longTime ?? (parseInt(field(h, 136, 12).trim() || '0', 8) || 0);
      if (kind === '0' || kind === '\0' || kind === '5') out.push({ name: name.replace(/\/+$/, ''), offset: body, size: len, dir: kind === '5', exec: kind !== '5' && (mode & 0o100) !== 0, mtime: kind === '5' ? 0 : mtime });
      else if (kind === '2') out.push({ name: name.replace(/\/+$/, ''), offset: body, size: 0, dir: false, link: longLink ?? field(h, 157, 100) });
      longLink = null; longTime = null;
    }
    at = body + Math.ceil(len / 512) * 512;
  }
  return out;
}

// ---- the drive: the layers stacked ----
// A Windows drive matches names without regard to case; a Linux one (caseSensitive) exactly, and has symbolic links
// and executable bits (docs/spec/image.md#files)
export class Drive {
  // layers: [{ entries (parseTar's), read(offset, length) -> Uint8Array }], lowest first
  constructor(layers, { caseSensitive = false } = {}) {
    this.cs = caseSensitive; this.links = false;
    this.nodes = new Map([['', { dir: true, name: '', children: new Map() }]]);
    layers.forEach((layer, k) => { for (const e of layer.entries) this.#add(e, k, layer); });
  }
  #key(p) { return this.cs ? p : p.toLowerCase(); }
  #parent(path) {
    const i = path.lastIndexOf('/'); const dir = i < 0 ? '' : path.slice(0, i);
    if (!this.nodes.has(this.#key(dir))) this.#add({ name: dir, dir: true }, -1, null);
    return this.nodes.get(this.#key(dir));
  }
  #add(e, k, layer) {
    const base = e.name.slice(e.name.lastIndexOf('/') + 1), lower = this.#key(e.name);
    if (base.startsWith('.wh.')) { // a whiteout: what the layers below had there is gone
      const gone = this.#key(e.name.slice(0, e.name.length - base.length) + base.slice(4));
      for (const key of [...this.nodes.keys()]) if (key === gone || key.startsWith(gone + '/')) this.nodes.delete(key);
      this.#parent(gone).children.delete(gone.slice(gone.lastIndexOf('/') + 1));
      return;
    }
    if (!e.name) return;
    const parent = this.#parent(e.name), old = this.nodes.get(lower);
    if (e.dir && old?.dir) return;
    const node = e.dir ? { dir: true, name: base, children: new Map() } : e.link !== undefined ? { dir: false, name: base, size: 0, link: e.link }
      : { dir: false, name: base, size: e.size, offset: e.offset, layer: k, read: layer?.read, file: layer?.file, exec: !!e.exec, sha256: e.sha256, mtime: e.mtime || 0, pieces: e.pieces };
    if (e.link !== undefined) this.links = true;
    this.nodes.set(lower, node); parent.children.set(this.#key(base), node);
  }
  // the node at a path; its links followed (the last one too unless `follow` is false), as a kernel resolves a path
  node(path, follow = true) {
    const parts = path.split('/').filter((x) => x && x !== '.');
    if (!this.links) return this.nodes.get(this.#key(parts.join('/'))) || null;
    let cur = [], hops = 0;
    while (parts.length) {
      const p = parts.shift();
      if (p === '..') { cur.pop(); continue; }
      const n = this.nodes.get(this.#key([...cur, p].join('/')));
      if (!n) return null;
      if (n.link === undefined || (!parts.length && !follow)) { cur.push(p); if (!parts.length) return n; continue; }
      if (++hops > 40) return null;
      const t = n.link.split('/').filter((x) => x && x !== '.');
      if (n.link.startsWith('/')) cur = [];
      parts.unshift(...t);
    }
    return this.nodes.get('') || null;
  }
  link(path) { const n = this.node(path, false); return n && n.link !== undefined ? n.link : null; }       // a link's target, or null
  exec(path) { const n = this.node(path); return !n || n.dir ? -1 : n.exec ? 1 : 0; }                     // the executable bit
  stat(path) { const n = this.node(path); return !n ? -1 : n.dir ? -2 : n.size; }                     // as the runtime's host_stat
  mtime(path) { const n = this.node(path); return !n ? -1 : n.dir || n.link !== undefined ? 0 : n.mtime || 0; }   // as host_mtime: seconds since 1970, 0 none
  list(path) { const n = this.node(path); if (!n?.dir) return null; return [...n.children.values()].map((c) => c.name + (c.dir ? '/' : '') + '\n').join(''); }
  // up to `length` bytes at `offset` of a file, or null
  read(path, offset = 0, length = Infinity) {
    const n = this.node(path); if (!n || n.dir) return null;
    const o = Math.min(offset, n.size), len = Math.min(length, n.size - o);
    return n.read(n.offset + o, len);
  }
  files() { return [...this.nodes.entries()].filter(([, n]) => !n.dir).length; }
  sha256(path) { const n = this.node(path); return n && !n.dir ? n.sha256 ?? null : null; }       // a file's hash, when the drive was made from drive.json
  pieces(path) { const n = this.node(path); return n && !n.dir ? n.pieces ?? null : null; }       // and its pieces' hashes, for a large file
  // every entry below the root, a folder before what it holds, each with its path as written (its case kept)
  *walk(node = this.nodes.get(''), at = '') {
    for (const c of node.children.values()) {
      const path = at ? `${at}/${c.name}` : c.name;
      yield { path, node: c };
      if (c.dir) yield* this.walk(c, path);
    }
  }
  // The drive from its drive.json (docs/spec/image.md#an-image-over-http): its files are read by their sha256
  static fromIndex(index) {
    if (index.schema !== 1) throw new Error(`image: drive.json is of schema ${index.schema}: this host reads schema 1`);
    const entries = index.entries.map((e) => ({ name: e.path, dir: e.type === 'd', exec: e.type === 'x', size: e.size ?? 0, sha256: e.sha256, mtime: e.mtime ?? 0, pieces: e.pieces, ...(e.type === 'l' ? { link: e.target } : {}) }));
    return new Drive([{ entries, read: null }], { caseSensitive: !!index.case_sensitive });
  }
}
// drive.json's document (schema 1) for a drive whose files' hashes are known: hashOf(node) -> hex. Entries sorted by
// path, byte by byte, as the tree digest's lines are. A file larger than LARGE_FILE also has `pieces`, the sha256 of
// each PIECE bytes of it in order: a host reads it by ranges (a large file), and checks each piece it reads
export const LARGE_FILE = 64 << 20, PIECE = 1 << 20;
export function pieceHashes(data, sha) { const r = []; for (let o = 0; o < data.length; o += PIECE) r.push(sha(data.subarray(o, o + PIECE))); return r; }
export function driveIndex(drive, hashOf, piecesOf = null) {
  const entries = [];
  for (const { path, node } of drive.walk()) {
    if (node.dir) entries.push({ path, type: 'd' });
    else if (node.link !== undefined) entries.push({ path, type: 'l', target: node.link });
    else entries.push({ path, type: drive.cs && node.exec ? 'x' : 'f', sha256: hashOf(node), size: node.size, ...(node.mtime ? { mtime: node.mtime } : {}), ...(node.size > LARGE_FILE && piecesOf ? { pieces: piecesOf(node) } : {}) });
  }
  const enc = new TextEncoder(), cmp = (a, b) => { const x = enc.encode(a), y = enc.encode(b); for (let i = 0; i < x.length && i < y.length; i++) if (x[i] !== y[i]) return x[i] - y[i]; return x.length - y.length; };
  entries.sort((a, b) => cmp(a.path, b.path));
  return { schema: 1, case_sensitive: drive.cs, entries };
}

// ---- Node: an image in a folder ----
// { config, manifest, digest, settings, drive, wasm (bytes; with { wasm: false } not read) }. Every blob is checked
// against its digest unless { verify: false } (the workers of a process that has checked them), but a file layer
// larger than CHECK_LAYER: the app reads its files by their offsets, when it asks for them, and the layer is not read
// through first (22 GB took 20 s and filled the page cache: docs/images.md#large-apps). Its headers are read; the
// builder hashed it as it wrote it, and a server that sends its files gives each one's sha256 (drive.json), which the
// page checks. Each layer's `file` is its blob's path (tools/serve.mjs sends a file's bytes from there)
export const CHECK_LAYER = 1 << 30;
export async function openImageDir(dir, { verify = true, wasm = true } = {}) {
  const fs = await import('node:fs'), path = await import('node:path'), crypto = await import('node:crypto');
  const file = (rel) => path.join(dir, rel);
  const check = (digest) => {
    if (!verify) return;
    const h = crypto.createHash('sha256'), fd = fs.openSync(file(blobPath(digest)), 'r'), buf = Buffer.alloc(1 << 22);
    for (let n; (n = fs.readSync(fd, buf, 0, buf.length, null)) > 0;) h.update(buf.subarray(0, n));
    fs.closeSync(fd);
    if (`sha256:${h.digest('hex')}` !== digest) throw new Error(`image ${dir}: blob ${digest} does not have that digest`);
  };
  const json = (digest) => { check(digest); return JSON.parse(fs.readFileSync(file(blobPath(digest)), 'utf8')); };
  const index = JSON.parse(fs.readFileSync(file('index.json'), 'utf8'));
  const desc = manifestOf(index), manifest = json(desc.digest);
  const { layers, module } = checkManifest(manifest);
  const config = checkConfig(json(manifest.config.digest));
  const drive = new Drive(layers.map((l) => {
    if (l.size <= CHECK_LAYER) check(l.digest);
    const f = file(blobPath(l.digest)), fd = fs.openSync(f, 'r');
    const read = (offset, length) => { const b = Buffer.alloc(length); fs.readSync(fd, b, 0, length, offset); return new Uint8Array(b.buffer, b.byteOffset, length); };
    return { entries: parseTar(read, l.size), read, file: f };
  }), { caseSensitive: CASE_SENSITIVE.has(config.os) });
  let bytes = null;
  if (wasm) { check(module.digest); bytes = fs.readFileSync(file(blobPath(module.digest))); }
  return { dir, digest: desc.digest, manifest, config, settings: settings(config), drive, wasm: bytes };
}
export async function isImageDir(p) {
  const fs = await import('node:fs'), path = await import('node:path');
  try { return fs.statSync(path.join(p, 'oci-layout')).isFile() && fs.statSync(path.join(p, 'index.json')).isFile(); } catch { return false; }
}

// ---- the browser: the page reads the documents and the module through a source: the server, or this origin's
// OPFS. An image exported for a web server (tools/web-export.mjs, docs/spec/image.md#an-image-over-http) has a
// drive.json, and its files are at ../../../files/sha256/<hex>; one served by tools/serve.mjs from its folder has its
// drive below <image>/c/ instead. An image kept in OPFS (docs/building-in-the-page.md) is the exported tree:
// pisco-build/images/<app>/<v>/ and pisco-build/files/sha256/<hex>.
// A source is { where (for messages), read(rel, { cache, onBytes }) -> the bytes, or null when there is no such
// file, files(hexes) -> what the workers find a file by its sha256 in (fileUrl), layers (the drive below
// <image>/c/, or null) }
export function httpSource(url) {
  const base = url.endsWith('/') ? url : url + '/';
  return {
    where: base, layers: `${base}c/`,
    async read(rel, { cache = true, onBytes = () => {} } = {}) {
      const r = await fetch(base + rel, cache ? {} : { cache: 'no-cache' });
      if (r.status === 404) return null;
      if (!r.ok) throw new Error(`image: ${base + rel}: ${r.status}`);
      const parts = [], reader = r.body.getReader(); let n = 0;
      for (let c; !(c = await reader.read()).done;) { parts.push(c.value); n += c.value.length; onBytes(c.value.length); }
      const bytes = new Uint8Array(n); n = 0; for (const p of parts) { bytes.set(p, n); n += p.length; }
      return bytes;
    },
    files: async () => new URL('../../../files/sha256/', base).href,   // (a file's size is checked when it is read)
  };
}
// An image in this origin's OPFS. A worker reads a file by a synchronous request, and it can make one to the blob URL
// of an OPFS file, with a Range too (measured in Chrome 158 for BP5: docs/folded.md#bp5-player-from-opfs). So `files`
// is a map from each file's hash to such a URL, made before the app starts (about 0.7 ms a file, made side by side)
export function opfsSource(app, version) {
  const top = ['pisco-build', 'images', app, version], where = `opfs:${top.join('/')}/`;
  const missing = (e) => e?.name === 'NotFoundError' || e?.name === 'TypeError';   // (TypeError: a name OPFS does not take)
  const folder = async (parts) => {
    if (typeof navigator.storage?.getDirectory !== 'function') throw new Error('this browser has no OPFS');
    let d = await navigator.storage.getDirectory(); for (const p of parts) d = await d.getDirectoryHandle(p); return d; };
  return {
    where, layers: null,
    async read(rel, { onBytes = () => {} } = {}) {
      const parts = rel.split('/');
      try {
        const f = await (await (await folder([...top, ...parts.slice(0, -1)])).getFileHandle(parts.at(-1))).getFile();
        const bytes = new Uint8Array(await f.arrayBuffer()); onBytes(bytes.length); return bytes;
      } catch (e) { if (missing(e)) return null; throw new Error(`image: ${where}${rel}: ${e.message}`); }
    },
    // each file must be there with the size drive.json gives: a copy stopped part way leaves files that are empty or
    // short (getFileHandle with create makes the file before its bytes are written), and such an image is refused here
    async files(sizes) {
      const d = await folder(['pisco-build', 'files', 'sha256']).catch((e) => { if (missing(e)) return null; throw e; });
      const gone = [], short = [], urls = new Map(await Promise.all([...sizes].map(async ([h, size]) => {
        let f; try { f = await (await d.getFileHandle(h)).getFile(); } catch (e) { if (d && !missing(e)) throw e; gone.push(h); return [h, null]; }
        if (f.size !== size) { short.push(`${h} (${f.size} bytes, not ${size})`); return [h, null]; }
        return [h, URL.createObjectURL(f)];
      })));
      if (gone.length) throw new Error(`image: ${gone.length} of the drive's files are not in OPFS (pisco-build/files/sha256/), ${gone[0]} among them`);
      if (short.length) throw new Error(`image: ${short.length} of the drive's files in OPFS do not have their size, ${short[0]} among them`);
      return urls;
    },
  };
}
// A file's URL from its sha256 (hex): `files` is the server's folder of files, or OPFS's map (above)
export const fileUrl = (files, hex) => (typeof files === 'string' ? files + hex : files.get(hex) ?? null);
// The image's documents (index.json, the manifest, the config), each blob checked against its digest; the drive and
// the modules when asked. onBytes(n): the bytes as they come (the page's `fetching`)
export async function readImage(source, { onBytes = () => {} } = {}) {
  const get = async (rel, digest) => {
    const bytes = await source.read(rel, { cache: !!digest, onBytes });
    if (!bytes) throw new Error(`image: ${source.where}${rel}: not found`);
    if (digest) {
      const h = [...new Uint8Array(await crypto.subtle.digest('SHA-256', bytes))].map((b) => b.toString(16).padStart(2, '0')).join('');
      if (`sha256:${h}` !== digest) throw new Error(`image: blob ${digest} does not have that digest`);
    }
    return bytes;
  };
  const index = JSON.parse(utf8.decode(await get('index.json')));
  const desc = manifestOf(index), manifest = JSON.parse(utf8.decode(await get(blobPath(desc.digest), desc.digest)));
  const { module } = checkManifest(manifest);
  const config = checkConfig(JSON.parse(utf8.decode(await get(blobPath(manifest.config.digest), manifest.config.digest))));
  // the rest when it is wanted (after the page has checked what the app needs): the drive, the modules
  const image = { where: source.where, digest: desc.digest, manifest, config, settings: settings(config), module, driveIndex: null, files: null, drive: null,
    wasm: () => get(blobPath(module.digest), module.digest), blob: (digest) => get(blobPath(digest), digest) };
  image.loadDrive = async () => {
    const d = await source.read('drive.json', { cache: false, onBytes });
    image.driveIndex = d ? JSON.parse(utf8.decode(d)) : null;
    if (image.driveIndex) image.files = await source.files(new Map(image.driveIndex.entries.filter((e) => e.sha256).map((e) => [e.sha256, e.size ?? 0])));
    else if (source.layers) image.drive = source.layers;
    else throw new Error(`image: ${source.where}drive.json: not found`);
    return image;
  };
  return image;
}
