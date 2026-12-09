// SPDX-License-Identifier: GPL-2.0-or-later
// What the builder keeps, in this origin's OPFS (docs/folded.md#bp2-builder-in-a-page), apart from the player's saves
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
//   pisco-build/cache/.kept.json          what of the cache is whole: the files (with their sizes) and folders the
//                                         last sync left (Mirror)
// Every file is written whole: as <name>.writing~ (createWritable, then close), then moved to its name. `root` is
// the origin's directory (navigator.storage.getDirectory(), or node.mjs's stand-in over a folder).
const split = (p) => p.split('/').filter(Boolean);

export class Store {
  constructor(root) { this.root = root; }
  // (a browser that cannot move a file is refused: without it a file would be at its name before it is whole)
  static async open(root) {
    if (typeof FileSystemFileHandle !== 'undefined' && !('move' in FileSystemFileHandle.prototype)) throw new Error('this browser cannot move a file in OPFS (FileSystemFileHandle.move): it cannot keep a build here');
    return new Store(await (await root).getDirectoryHandle('pisco-build', { create: true }));
  }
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
  // whether the file is there (and of that size, when one is given)
  async has(path, size = null) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'));
    if (!d) return false;
    try { const f = await (await d.getFileHandle(name)).getFile(); return size === null || f.size === size; } catch { return false; }
  }
  // (getFileHandle makes the file at once, empty: a tab closed before `close` would leave a file at its name that is
  // not whole. So it is written as <name>.<random>.writing~ and moved to its name once closed; such a file is never
  // read, and `sweep` removes it. Its name is its own: a closed tab's worker may still hold one open for a while.
  // `fixed`: <name>.writing~, for a file whose last whole copy is wanted when the move was cut (.kept.json))
  async write(path, data, { fixed = false } = {}) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'), true);
    const h = await d.getFileHandle(fixed ? `${name}.writing~` : `${name}.${Math.random().toString(36).slice(2, 10)}.writing~`, { create: true });
    const w = await h.createWritable();
    try { await w.write(data); await w.close(); } catch (e) { await w.abort?.().catch(() => {}); throw e; }
    await d.removeEntry(name).catch(() => {}); await h.move(name);
  }
  // what closed tabs left being written, anywhere below pisco-build/ (a part of the toolchain can be 75 MB), but for
  // `keep` (a .kept.json.writing~, which Mirror.load reads). One a closed tab's worker still holds is left for the
  // next time
  async sweep(keep = []) {
    let removed = 0, left = 0;
    for await (const [p, h] of this.walk('')) if (h && p.endsWith('.writing~') && !keep.includes(p)) { if (await this.remove(p, { busy: true })) removed++; else left++; }
    return { removed, left };
  }
  // `busy`: a file another worker still holds (a closed tab's, which the browser has not ended yet) is left, and the
  // answer is false
  async remove(path, { busy = false } = {}) {
    const p = split(path), name = p.pop(), d = await this.dir(p.join('/'));
    if (!d) return true;
    try { await d.removeEntry(name, { recursive: true }); return true; }
    catch (e) {
      if (e.name === 'NotFoundError') return true;
      if (busy && (e.name === 'NoModificationAllowedError' || e.name === 'InvalidModificationError')) return false;
      throw e;
    }
  }
  async move(from, to) {
    const p = split(from), name = p.pop(), d = await this.dir(p.join('/'));
    await d.removeEntry(split(to).pop()).catch(() => {});
    await (await d.getFileHandle(name)).move(split(to).pop());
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

// pisco's cache, held in memory while a build runs and kept in OPFS. pisco trusts a folder of its cache that is
// there (an extraction, a lift), so OPFS must never keep half of one: `sync` writes what is new or changed first,
// then .kept.json (every file with its size, every folder: the memory's cache as it is now), and only then removes
// what pisco removed or moved away. `load` takes only what .kept.json lists, and drops a folder of the cache's
// (lift/<key>, extract/<key>, ...) whole if a file it lists is missing or of another size; what it does not list (a
// sync a closed tab cut short) is removed. One sync at a time: each waits for the one before
const KEPT = '.kept.json';
const group = (p) => p.split('/').slice(0, 2).join('/');
export class Mirror {
  constructor(store, path, fs) { this.store = store; this.path = path; this.fs = fs; this.known = new Map(); this.chain = Promise.resolve(); this.written = 0; }
  // fs: { walk(), put(path, bytes), mkdir(path), remove(path) } over the memory's folder (build.mjs)
  async load() {
    // (.kept.json is written as .kept.json.writing~, the old one removed, and that moved to its name: a tab closed
    // between the two leaves only the new list, whole, under the other name)
    const at = `${this.path}/${KEPT}`, json = (p) => this.store.json(p).catch(() => null);
    let kept = await json(at);
    if (kept) await this.store.remove(`${at}.writing~`, { busy: true });
    else if ((kept = await json(`${at}.writing~`))) await this.store.move(`${at}.writing~`, at);
    kept ||= { files: {}, dirs: [] };
    const files = new Map(Object.entries(kept.files)), dirs = new Set(kept.dirs), bad = new Set(), loaded = new Map();
    for (const [p, size] of files) {
      const data = await this.store.read(`${this.path}/${p}`);
      if (!data || data.length !== size) { bad.add(group(p)); continue; }
      loaded.set(p, data);
    }
    const ok = (p) => !bad.has(group(p));
    let n = 0, bytes = 0;
    for (const d of [...dirs].sort()) if (ok(d)) { this.fs.mkdir(d); this.known.set(d, 'dir'); }
    for (const [p, data] of loaded) if (ok(p)) { this.known.set(p, this.fs.put(p, data)); n++; bytes += data.length; }
    // what is not whole goes
    const gone = [];
    for await (const [p] of this.store.walk(this.path, { dirs: true })) if (p !== KEPT && !this.known.has(p)) gone.push(p);
    for (const p of gone.sort().reverse()) await this.store.remove(`${this.path}/${p}`, { busy: true });
    return { files: n, bytes, dropped: [...bad], removed: gone.length };
  }
  sync() { return (this.chain = this.chain.then(() => this.#sync())); }
  async #sync() {
    const now = new Map();
    for (const [p, node] of this.fs.walk()) now.set(p, node);
    const changed = (p) => this.known.has(p) && (this.known.get(p) === 'dir') !== (now.get(p) === 'dir');
    // 1. what is new or changed (a file and a folder of the same name: the old one goes first)
    for (const p of [...now.keys()].filter(changed).sort().reverse()) { await this.store.remove(`${this.path}/${p}`); this.known.delete(p); }
    for (const [p, node] of now) {
      if (node === 'dir') { if (!this.known.has(p)) { await this.store.dir(`${this.path}/${p}`, true); this.known.set(p, 'dir'); } continue; }
      if (this.known.get(p) === node && !node.dirty) continue;
      node.dirty = false;
      await this.store.write(`${this.path}/${p}`, node.data); this.known.set(p, node); this.written++;
    }
    // 2. the list of what is whole
    const files = {}, dirs = [];
    for (const [p, node] of now) if (node === 'dir') dirs.push(p); else files[p] = node.data.length;
    await this.store.write(`${this.path}/${KEPT}`, new TextEncoder().encode(JSON.stringify({ schema: 1, files, dirs })), { fixed: true });
    // 3. what is gone (a folder moved away), deepest first
    for (const p of [...this.known.keys()].filter((p) => !now.has(p)).sort().reverse()) { await this.store.remove(`${this.path}/${p}`); this.known.delete(p); }
  }
}
