// SPDX-License-Identifier: GPL-2.0-or-later
// The builder in Node (tests/pagebuild.mjs): what a page has and Node has not, over this machine's files.
//   opfsAt(dir)    a stand-in for the origin's OPFS directory: the calls opfs.mjs makes (getDirectoryHandle,
//                  getFileHandle, removeEntry, entries, getFile, createWritable), over a folder. A file written is
//                  renamed into place when closed, as OPFS makes it visible only then
//   spawnNode()    a compiler (clang-worker.mjs) on a worker thread, as compile.mjs takes one
//   bundleAt(dir)  a bundle tools/builder-bundle.sh wrote: <dir>/play/<v>/builder.json and <dir>/files/sha256/
import fs from 'node:fs'; import path from 'node:path'; import { Worker } from 'node:worker_threads';

const notFound = (p) => Object.assign(new Error(`${p}: not found`), { name: 'NotFoundError' });
const mismatch = (p) => Object.assign(new Error(`${p}: of another kind`), { name: 'TypeMismatchError' });
class FileHandle {
  constructor(p) { this.p = p; this.kind = 'file'; this.name = path.basename(p); }
  async getFile() { const b = fs.readFileSync(this.p); return { size: b.length, arrayBuffer: async () => b.buffer.slice(b.byteOffset, b.byteOffset + b.length) }; }
  async move(name) { const to = path.join(path.dirname(this.p), name); fs.renameSync(this.p, to); this.p = to; this.name = name; }
  async createWritable() {
    const tmp = `${this.p}.crswap`, fd = fs.openSync(tmp, 'w');
    return { write: async (d) => { fs.writeSync(fd, d instanceof Uint8Array ? d : new Uint8Array(d)); }, close: async () => { fs.closeSync(fd); fs.renameSync(tmp, this.p); },
      abort: async () => { fs.closeSync(fd); fs.rmSync(tmp, { force: true }); } };
  }
}
class DirHandle {
  constructor(p) { this.p = p; this.kind = 'directory'; this.name = path.basename(p); }
  async getDirectoryHandle(name, { create = false } = {}) {
    const p = path.join(this.p, name);
    if (!fs.existsSync(p)) { if (!create) throw notFound(p); fs.mkdirSync(p); } else if (!fs.statSync(p).isDirectory()) throw mismatch(p);
    return new DirHandle(p);
  }
  async getFileHandle(name, { create = false } = {}) {
    const p = path.join(this.p, name);
    if (!fs.existsSync(p)) { if (!create) throw notFound(p); fs.writeFileSync(p, ''); } else if (!fs.statSync(p).isFile()) throw mismatch(p);
    return new FileHandle(p);
  }
  async removeEntry(name, { recursive = false } = {}) {
    const p = path.join(this.p, name);
    if (!fs.existsSync(p)) throw notFound(p);
    fs.rmSync(p, { recursive });
  }
  async *entries() {
    for (const e of fs.readdirSync(this.p, { withFileTypes: true }).sort((a, b) => (a.name < b.name ? -1 : 1))) {
      if (e.name.endsWith('.crswap')) continue;
      yield [e.name, e.isDirectory() ? new DirHandle(path.join(this.p, e.name)) : new FileHandle(path.join(this.p, e.name))];
    }
  }
}
export function opfsAt(dir) { fs.mkdirSync(dir, { recursive: true }); return new DirHandle(path.resolve(dir)); }

// end(): the worker is asked to exit after the job it has, and terminated only if it has not after a few seconds; a
// promise of its exit. (Node 24.22 once stopped with a V8 fatal error, "jit_page_->allocations_.erase", when
// terminate() ended threads that held clang-wasm's module while a build cut short ended its compilers)
export function spawnNode() {
  const w = new Worker(new URL('./clang-worker.mjs', import.meta.url));
  let exited = false; const gone = new Promise((resolve) => w.once('exit', () => { exited = true; resolve(); }));
  const end = () => {
    if (exited) return gone;
    w.postMessage({ exit: true });
    const t = setTimeout(() => w.terminate(), 5000); t.unref?.();
    return gone.then(() => clearTimeout(t));
  };
  return { post: (m, t) => w.postMessage(m, t), on: (f, err) => { w.on('message', f); w.on('error', err); }, end };
}

export function bundleAt(dir) {
  const play = path.join(dir, 'play'), v = fs.readdirSync(play).find((x) => fs.existsSync(path.join(play, x, 'builder.json')));
  if (!v) throw new Error(`${dir}: no play/<v>/builder.json (tools/builder-bundle.sh)`);
  const json = JSON.parse(fs.readFileSync(path.join(play, v, 'builder.json'), 'utf8'));
  return { json, async get(hex, onBytes) { const b = new Uint8Array(fs.readFileSync(path.join(dir, 'files/sha256', hex))); onBytes(b.length); return b; } };
}
