// SPDX-License-Identifier: GPL-2.0-or-later
// What the builder keeps, in this origin's OPFS (docs/building-in-the-page.md#bp2), apart from the player's saves
// (pisco/):
//   pisco-build/toolchain/<sha256>        a part of the bundle (builder.json): pisco.wasm, lifter.wasm, the kit,
//                                         the sysroot, clang's modules and files
//   pisco-build/inputs/sha256/<hex>       a file the person dropped
//   pisco-build/cache/                    pisco's cache, as `pisco page` leaves it: the extraction, the lifted C and
//                                         its objects, the runtime's objects, the link. A build stopped goes on
//                                         from here
//   pisco-build/images/<app>/<v>/         an app built, as a web server serves it: index.json, blobs/sha256/ (the
//                                         manifest, the config, the module) and drive.json (drive.mjs)
//   pisco-build/files/sha256/<hex>        the files of the drives, once each
//   pisco-build/jobs/<id>.json            a build: its app, input, state and times
// Every file is written whole (createWritable, then close) and only then is it there. `root` is the origin's
// directory (navigator.storage.getDirectory(), or node.mjs's stand-in over a folder).
const split = (p) => p.split('/').filter(Boolean);

export class Store {
  constructor(root) { this.root = root; }
  static async open(root) { return new Store(await (await root).getDirectoryHandle('pisco-build', { create: true })); }
  // the folder at a path (made when `create`), or null
  async dir(path, create = false) {
    let d = this.root;
    for (const x of split(path)) { try { d = await d.getDirectoryHandle(x, { create }); } catch (e) { if (e.name === 'NotFoundError' || e.name === 'TypeMismatchError') return null; throw e; } }
    return d;
  }
  async read(path) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'));
    if (!d) return null;
    try { return new Uint8Array(await (await (await d.getFileHandle(name)).getFile()).arrayBuffer()); }
    catch (e) { if (e.name === 'NotFoundError' || e.name === 'TypeMismatchError') return null; throw e; }
  }
  async has(path) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'));
    if (!d) return false;
    try { await d.getFileHandle(name); return true; } catch { return false; }
  }
  // (getFileHandle makes the file at once, empty: a tab closed before `close` would leave an empty object that
  // pisco takes as compiled. So it is written as <name>.writing~ and moved to its name once closed, where the browser
  // can move a file (Chrome, Firefox, Safari 17); such a file is never read, and is removed when found)
  async write(path, data) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'), true);
    const movable = typeof FileSystemFileHandle === 'undefined' || 'move' in FileSystemFileHandle.prototype;   // (node.mjs's can)
    const h = await d.getFileHandle(movable ? `${name}.writing~` : name, { create: true });
    const w = await h.createWritable();
    try { await w.write(data); await w.close(); } catch (e) { await w.abort?.().catch(() => {}); throw e; }
    if (h.name !== name) { await d.removeEntry(name).catch(() => {}); await h.move(name); }
  }
  async remove(path) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'));
    if (d) await d.removeEntry(name, { recursive: true }).catch((e) => { if (e.name !== 'NotFoundError') throw e; });
  }
  // every file below a folder: [path from it, FileSystemFileHandle]; and its folders, when `dirs`
  async *walk(path, { dirs = false } = {}) {
    const d = await this.dir(path);
    if (!d) return;
    const go = async function* (h, at) {
      for await (const [name, c] of h.entries()) {
        const p = at ? `${at}/${name}` : name;
        if (c.kind === 'directory') { if (dirs) yield [p, null]; yield* go(c, p); } else yield [p, c];
      }
    };
    yield* go(d, '');
  }
  async json(path) { const b = await this.read(path); return b && JSON.parse(new TextDecoder().decode(b)); }
  async writeJson(path, v) { await this.write(path, new TextEncoder().encode(JSON.stringify(v, null, 1) + '\n')); }
}

// pisco's cache, held in memory while a build runs and kept in OPFS: `load` reads what OPFS has into the memory's
// tree; `sync` writes what changed since (a file written or moved there) and removes what pisco removed or moved
// away. One sync at a time: each waits for the one before
export class Mirror {
  constructor(store, path, fs) { this.store = store; this.path = path; this.fs = fs; this.known = new Map(); this.chain = Promise.resolve(); this.written = 0; }
  // fs: { walk(), put(path, bytes), mkdir(path) } over the memory's folder (build.mjs)
  async load() {
    let n = 0, bytes = 0;
    for await (const [p, h] of this.store.walk(this.path, { dirs: true })) {
      if (h && p.endsWith('.writing~')) { await this.store.remove(`${this.path}/${p}`); continue; }   // (a write a closed tab left)
      if (!h) { this.fs.mkdir(p); this.known.set(p, 'dir'); continue; }
      const data = new Uint8Array(await (await h.getFile()).arrayBuffer());
      this.known.set(p, this.fs.put(p, data)); n++; bytes += data.length;
    }
    return { files: n, bytes };
  }
  sync() { return (this.chain = this.chain.then(() => this.#sync())); }
  async #sync() {
    const now = new Map();
    for (const [p, node] of this.fs.walk()) now.set(p, node);
    // what is gone first (a folder moved away), deepest first
    for (const p of [...this.known.keys()].filter((p) => !now.has(p) || (this.known.get(p) === 'dir') !== (now.get(p) === 'dir')).sort().reverse()) {
      await this.store.remove(`${this.path}/${p}`); this.known.delete(p);
    }
    for (const [p, node] of now) {
      if (node === 'dir') { if (!this.known.has(p)) { await this.store.dir(`${this.path}/${p}`, true); this.known.set(p, 'dir'); } continue; }
      if (this.known.get(p) === node && !node.dirty) continue;
      node.dirty = false;
      await this.store.write(`${this.path}/${p}`, node.data); this.known.set(p, node); this.written++;
    }
  }
}
