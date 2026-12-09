// SPDX-License-Identifier: GPL-2.0-or-later
// Files in memory, and a WASI program run over them (docs/folded.md#bp2-builder-in-a-page): browser_wasi_shim's
// Directory and File (web/third_party/browser_wasi_shim), the tree pisco.wasm and lifter.wasm see. Paths are
// absolute and case-sensitive, as on Linux.
import { WASI, File, Directory, OpenFile, PreopenDirectory, ConsoleStdout } from '../third_party/browser_wasi_shim/index.js';
import { parseTar } from '../image.mjs';
export { File, Directory };

// The shim makes a file exactly as long as each write needs, so a file written 8 KiB at a time is copied whole at
// every write. Here it grows by half again (at most 64 MiB more) in a buffer of its own; `data` stays a view of its
// length. A file written to is marked `dirty`, for what keeps the files (opfs.mjs)
const ours = new WeakSet();
function room(file, end) {
  const d = file.data;
  if (end <= d.length) return;
  if (ours.has(d.buffer) && d.byteOffset === 0 && end <= d.buffer.byteLength) { file.data = new Uint8Array(d.buffer, 0, end); return; }
  const buf = new ArrayBuffer(Math.max(end, Math.min(d.length + (d.length >> 1), d.length + (64 << 20)), 4096));
  ours.add(buf);
  const next = new Uint8Array(buf, 0, end); next.set(d); file.data = next;
}
OpenFile.prototype.fd_write = function (data) {
  if (this.file.readonly) return { ret: 8, nwritten: 0 };   // ERRNO_BADF
  const at = Number(this.file_pos);
  room(this.file, at + data.byteLength); this.file.data.set(data, at); this.file.dirty = true;
  this.file_pos += BigInt(data.byteLength);
  return { ret: 0, nwritten: data.byteLength };
};
OpenFile.prototype.fd_pwrite = function (data, offset) {
  if (this.file.readonly) return { ret: 8, nwritten: 0 };
  room(this.file, Number(offset) + data.byteLength); this.file.data.set(data, Number(offset)); this.file.dirty = true;
  return { ret: 0, nwritten: data.byteLength };
};
const setSize = OpenFile.prototype.fd_filestat_set_size;
OpenFile.prototype.fd_filestat_set_size = function (size) {
  const n = Number(size);
  if (n <= this.file.data.length) { this.file.data = this.file.data.slice(0, n); this.file.dirty = true; return 0; }
  this.file.dirty = true;
  return setSize.call(this, size);
};

// A file's bytes as one copy of their own (a view of a larger buffer would post or keep the whole buffer)
export const own = (d) => (d.byteOffset === 0 && d.byteLength === d.buffer.byteLength ? d : d.slice());

export const tree = () => new Directory(new Map());
const parts = (p) => p.split('/').filter((x) => x && x !== '.');
// The node at a path below `dir`, or null
export function lookup(dir, path) {
  let n = dir;
  for (const x of parts(path)) { if (!(n instanceof Directory)) return null; n = n.contents.get(x); if (!n) return null; }
  return n;
}
// The folder at a path, made with its parents if missing
export function mkdirs(dir, path) {
  let n = dir;
  for (const x of parts(path)) {
    let c = n.contents.get(x);
    if (!(c instanceof Directory)) { c = new Directory(new Map()); n.contents.set(x, c); }
    n = c;
  }
  return n;
}
export function put(dir, path, data) {
  const p = parts(path), name = p.pop();
  const f = new File(data); mkdirs(dir, p.join('/')).contents.set(name, f);
  return f;
}
export function remove(dir, path) {
  const p = parts(path), name = p.pop(); const d = lookup(dir, p.join('/'));
  if (d instanceof Directory) d.contents.delete(name);
}
// Every file and folder below `dir`: [path, node], a folder before what it holds
export function* walk(dir, at = '') {
  for (const [name, n] of dir.contents) {
    const p = at ? `${at}/${name}` : name;
    yield [p, n];
    if (n instanceof Directory) yield* walk(n, p);
  }
}
// A tar's files into `dir` (the kit, the sysroot): views of the tar's bytes, not copies
export function untar(bytes, dir) {
  for (const e of parseTar((o, n) => bytes.subarray(o, o + n), bytes.length)) {
    if (e.dir) mkdirs(dir, e.name);
    else if (e.link === undefined) put(dir, e.name, bytes.subarray(e.offset, e.offset + e.size));
  }
  return dir;
}

// One run of a WASI program (pisco.wasm, lifter.wasm): its preopened folders by name ("/pisco", "." for the
// folder it runs in), what it printed, its exit status
export async function run(module, { args, env = {}, preopens, onStderr = null }) {
  const out = [], err = [];
  const fds = [new OpenFile(new File(new Uint8Array(0))), new ConsoleStdout((b) => out.push(b.slice())),
    new ConsoleStdout((b) => { err.push(b.slice()); if (onStderr) onStderr(b); }),
    ...Object.entries(preopens).map(([name, dir]) => new PreopenDirectory(name, dir.contents))];
  const wasi = new WASI(args, Object.entries(env).map(([k, v]) => `${k}=${v}`), fds, { debug: false });
  // (the shim counts an argument's characters for its size, and writes its UTF-8 bytes: a name that is not ASCII
  // would be written past the room the program made)
  wasi.wasiImport.args_sizes_get = (argc, size) => {
    const v = new DataView(wasi.inst.exports.memory.buffer), enc = new TextEncoder();
    v.setUint32(argc, args.length, true); v.setUint32(size, args.reduce((n, a) => n + enc.encode(a).length + 1, 0), true);
    return 0;
  };
  const inst = await WebAssembly.instantiate(module, { wasi_snapshot_preview1: wasi.wasiImport });
  const code = wasi.start(inst);
  return { code, stdout: concat(out), stderr: concat(err) };
}
export function concat(list) {
  const r = new Uint8Array(list.reduce((n, b) => n + b.length, 0)); let at = 0;
  for (const b of list) { r.set(b, at); at += b.length; }
  return r;
}
