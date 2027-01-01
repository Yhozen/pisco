// SPDX-License-Identifier: GPL-2.0-or-later
// One guest thread. Output and exit go to the page on this worker's port: the page reads them, whichever worker writes.
// The app's files come from its folder's URL (`dir`), or for an app image from its drive (`drive`: the file layers,
// served by tools/serve.mjs) where its folder is `folder` (web/image.mjs), or, for an image exported for a web server, its
// drive.json (`driveIndex`): what is on the drive is answered here, and a file is read by its sha256 from `files`: the
// server's folder of files, or for an image in OPFS a map from each hash to a blob URL (web/image.mjs fileUrl).
import { driveName, rootedName, Drive, fileUrl } from '../image.mjs';
import { sha256 } from '../sha256.mjs';
import { processImports } from '../kernel.mjs';
import { aheadOfReads } from './ahead.js';
import { pageClock } from '../clock.mjs';
// to the page, on this worker's own port; `app`: main.js's heard(), not the messages of a process or a machine below
const bus = { postMessage: (m, transfer) => postMessage({ app: m }, transfer) };
const gone = new Error('the process has ended');   // (thrown out of the app's code: kernel.mjs's end and exec, below)
const kinds = ['trap', 'instruction not lifted', 'import not implemented', 'indirect call to unknown code', 'image does not fit', 'fatal'];
// A pooled worker waits on its slot of `ctl` (state, tid, start argument): 1 = idle, 3 = claimed, 2 = to start;
// the page makes it 0 when it starts the slot's next worker (main.js, startPooled).
// `from`: the port the app's module comes through, from the worker that compiled it (module.js)
onmessage = (e) => {
  const { from, ...d } = e.data;
  if (from) from.onmessage = (m) => { from.close(); begin({ data: { ...d, module: m.data } }); }; else begin(e);
};
function begin(e) {
  const { pool } = e.data;
  if (pool && pool.slot >= 0) {
    const { ctl, slot } = pool, at = slot * 4;
    Atomics.store(ctl, at, 1);
    while (Atomics.load(ctl, at) !== 2) Atomics.wait(ctl, at, 1);
    // (a wasm64 build's start argument is 64 bits: its two halves)
    const tid = ctl[at + 1], start = e.data.wide ? BigInt(ctl[at + 2] >>> 0) | (BigInt(ctl[at + 3] >>> 0) << 32n) : ctl[at + 2];
    bus.postMessage({ refill: slot }); // the page starts a new worker for this slot: from here on the slot is that one's
    run({ ...e.data, tid, start });
  } else run(e.data);
}
function run(d) {
  const { module, memory, dir, drive = null, driveIndex = null, files: filesAt = null, folder = null, rooted = null, steam = null, tids, tid, args, env, start, pool, store = [], t0 = 0, kernel = null, programs = null, pid = 1, mode = 'start', wide = false } = d;
  // one monotonic clock for every thread (a page that gave no words for it ends the app: the fault would show nowhere else)
  let nowUs; try { nowUs = pageClock(t0, d.clockWords); } catch (e) { bus.postMessage({ out: `pisco: ${e.message}\n` }); bus.postMessage({ exit: 120, crash: e.message }); return; }
  const clock = () => nowUs() / 1000;
  const u8 = () => new Uint8Array(memory.buffer), dv = () => new DataView(memory.buffer);
  // a wasm64 build (docs/memory.md): its pointers and sizes are 64 bits, in WASI's structures too
  const W = wide ? 8 : 4;
  const A = wide ? (x) => x : (x) => x >>> 0;   // an address the runtime gives (a ring, a block): past 4 GiB in wasm64
  const getP = (a) => (wide ? Number(dv().getBigUint64(a, true)) : dv().getUint32(a, true));
  const setP = (a, v) => (wide ? dv().setBigUint64(a, BigInt(v), true) : dv().setUint32(a, v, true));
  const dec = new TextDecoder(), enc = new TextEncoder();
  const text = (p, n) => dec.decode(new Uint8Array(memory.buffer, A(p), A(n)).slice());
  // (crash: what went wrong, when the host ended the app rather than the app itself)
  const exit = (code, crash) => { bus.postMessage({ exit: code, ...(crash ? { crash } : {}) }); Atomics.wait(new Int32Array(new SharedArrayBuffer(4)), 0, 0); };
  const argv = ['app.wasm', ...args], envv = Object.entries(env).map(([k, v]) => `${k}=${v}`);
  const strings = (list, ptrs, buf) => { let p = buf; list.forEach((s, i) => { setP(ptrs + W * i, p); const b = enc.encode(s + '\0'); u8().set(b, p); p += b.length; }); return 0; };
  const sizes = (list, a, b) => { setP(a, list.length); setP(b, list.reduce((n, s) => n + enc.encode(s).length + 1, 0)); return 0; };
  const sleeper = new Int32Array(new SharedArrayBuffer(4));
  const wasi = {
    args_get: (p, b) => strings(argv, p, b), args_sizes_get: (a, b) => sizes(argv, a, b),
    environ_get: (p, b) => strings(envv, p, b), environ_sizes_get: (a, b) => sizes(envv, a, b),
    fd_write: (fd, iovs, n, written) => {
      let total = 0, s = '';
      for (let i = 0; i < n; i++) { const p = getP(iovs + 2 * W * i), len = getP(iovs + 2 * W * i + W); s += text(p, len); total += len; }
      if (fd === 1 || fd === 2) bus.postMessage({ out: s });
      setP(written, total); return fd === 1 || fd === 2 ? 0 : 8;
    },
    fd_read: (fd, iovs, n, read) => { setP(read, 0); return fd === 0 ? 0 : 8; },
    fd_close: () => 0, fd_seek: () => 70, fd_sync: () => 0,
    fd_fdstat_get: (fd, p) => { if (fd > 2) return 8; u8().fill(0, p, p + 24); dv().setUint8(p, 2); return 0; },
    fd_fdstat_set_flags: () => 0, fd_filestat_get: () => 8,
    fd_prestat_get: () => 8, fd_prestat_dir_name: () => 8, path_open: () => 44, path_filestat_get: () => 44,
    proc_exit: (code) => exit(code | 0),
    clock_time_get: (id, prec, out) => { const ns = id === 0 ? BigInt(Date.now()) * 1000000n : BigInt(Math.round(clock() * 1e6)); dv().setBigUint64(out, ns, true); return 0; },
    clock_res_get: (id, out) => { dv().setBigUint64(out, 1000n, true); return 0; },
    random_get: (p, n) => { const t = new Uint8Array(n); crypto.getRandomValues(t); u8().set(t, p); return 0; },
    sched_yield: () => 0,
    poll_oneoff: (subs, events, n, nevents) => {
      let ns = 0n;
      for (let i = 0; i < n; i++) { const base = subs + 48 * i; if (dv().getUint8(base + 8) === 0) { const t = dv().getBigUint64(base + 24, true); if (t > ns) ns = t; } }
      Atomics.wait(sleeper, 0, 0, Number(ns) / 1e6); setP(nevents, 0); return 0;
    },
  };
  // (a 32-bit app with more than 2 GiB of memory: its addresses come as negative i32s; as unsigned, each argument
  // that is a number, as in Node. A wasm64 build's come as BigInts, which the functions above take)
  if (!wide) for (const [k, f] of Object.entries(wasi)) wasi[k] = (...a) => f(...a.map((x) => (typeof x === 'number' ? x >>> 0 : x)));
  // the app's files, fetched on first use (a synchronous request: workers may block). A file of at most PIECE bytes is
  // fetched whole, and so is a file of a drive.json drive that has no hashes by piece, since it is checked against its
  // hash; any other by pieces, as it is read (below). Both are kept while they fit in HELD bytes a thread, what was
  // read longest ago going first, and the pieces in PIECES of those: a game of 22 GB reads gigabytes of files in a
  // session, and a worker that kept them all ran out of memory (docs/images.md#large-apps). What went is fetched again
  // (a file named by its hash is in the browser's HTTP cache, a range of it too when the server sends an ETag) and
  // checked again. A missing file is kept as null
  const PIECE = 1 << 20, HELD = 256 << 20, PIECES = 64 << 20;
  const files = new Map(); let held = 0, heldPieces = 0;
  const kept = (name) => { const f = files.get(name); if (f !== undefined) { files.delete(name); files.set(name, f); } return f; };
  const trim = (name) => { for (const [k, v] of files) { if (held + heldPieces <= HELD || k === name) break; files.delete(k); held -= v ? v.length : 0; } };
  const keep = (name, data) => { held += data ? data.length : 0; files.set(name, data); trim(name); };
  const enc_ = (p) => p.split('/').map(encodeURIComponent).join('/');
  // a name the runtime asks for: in the app's folder, or "c:/..." on the drive. An app run from a folder has no
  // drive: the folder stands for it, as in Node (web/run-node.mjs), so a DLL lifted from WINDOWS/system32 below the
  // folder is read from there. With a root (`rooted`, the page's &root=) that is a folder of the drive: null, nowhere
  const below = (name) => { const w = rootedName(name, rooted); return w?.path === undefined ? null : rooted.url + enc_(w.path); };
  const urlOf = (name) => (rooted ? below(name) : drive ? drive + enc_(driveName(name, folder)) : dir + enc_(name.replace(/^c:(\/|$)/i, '')));
  let index = null; const indexed = () => (index ??= Drive.fromIndex(driveIndex));   // (made when first asked: most pooled workers never are)
  // a request sent; false when it could not be made. A blob URL of an OPFS file (?from=opfs) stops working once the
  // file is changed or removed while the app runs: the request throws instead of answering 404, and the file is then
  // missing, as a 404 is
  const said = new Set(), say = (what, why) => { if (!said.has(what)) { said.add(what); bus.postMessage({ out: `pisco: ${what} ${why}\n` }); } };   // (once for each)
  const sent = (x, what) => {
    try { x.send(); return true; } catch (e) { say(what, `changed or was removed while the app ran (${e.message}): not read`); return false; }
  };
  const file = (name) => {
    if (!files.has(name)) {
      const h = driveIndex ? indexed().sha256(driveName(name, folder)) : null, u = driveIndex ? h && fileUrl(filesAt, h) : urlOf(name);
      let data = null;
      if (u) {
        const x = new XMLHttpRequest(); x.open('GET', u, false); x.responseType = 'arraybuffer';
        if (!sent(x, h ?? name)) { keep(name, null); return null; }
        if (x.status === 200) { data = new Uint8Array(x.response); bus.postMessage({ fetched: data.length }); }
        // a file named by its hash is checked against it (docs/spec/image.md#an-image-over-http)
        if (data && h && sha256(data) !== h) { bus.postMessage({ out: `pisco: ${u} does not have that sha256: not read\n` }); data = null; }
      }
      keep(name, data);
    }
    return kept(name);
  };
  // piece i of a file read by pieces, with a Range request: a game reads a texture of 700 KB out of a file of 50 MB, or
  // an archive of 88 MB a few bytes at a time, and needs neither the whole file nor a request a read. The pieces after it
  // up to `last` that are not here are asked for with it, at most RUN together: one read of many MB is a few requests.
  // Each is checked against its hash when there are hashes (drive.json's `pieces`, docs/spec/image.md#an-image-over-http).
  // null when it is not to be had (a message says why), or when the server sent the whole file instead of the range: a
  // folder's is then in `files`, kept as a small one is
  const pieces = new Map(), RUN = 16;
  const hold = (k, part) => { pieces.set(k, part); heldPieces += part.length; };
  const trimPieces = () => { for (const [k, v] of pieces) { if (heldPieces <= PIECES) break; pieces.delete(k); heldPieces -= v.length; } trim(null); };
  const ahead = aheadOfReads((list) => bus.postMessage({ ahead: list }), PIECE);   // (the next pieces of what is read a little at a time)
  const piece = (name, url, i, last, size, hashes) => {
    const key = (k) => `${k} ${name}`, have = pieces.get(key(i));
    if (have) { pieces.delete(key(i)); pieces.set(key(i), have); return have; }
    const came = ahead.take(key(i)); if (came) { hold(key(i), came); trimPieces(); return came; }
    let n = 1; while (n < RUN && i + n <= last && !pieces.has(key(i + n)) && !ahead.coming(key(i + n))) n++;
    const a = i * PIECE, b = Math.min(size, a + n * PIECE) - 1, u = url();
    const x = new XMLHttpRequest(); x.open('GET', u, false); x.responseType = 'arraybuffer'; x.setRequestHeader('Range', `bytes=${a}-${b}`);
    // (a browser sends one request for a URL at a time, for its cache: another thread's read of the same file would wait
    // for this one. A folder's file is not kept there, so it is asked for past the cache; an image's is. Not of another
    // origin, which would be asked first whether it takes the header)
    if (!hashes && new URL(u, location.href).origin === location.origin) x.setRequestHeader('Cache-Control', 'no-cache');
    if (!sent(x, hashes?.[i] ?? name)) return null;
    // (a folder's file that has another size now: the app reads what is there, as it would of a disk)
    const now = hashes ? NaN : parseInt(x.getResponseHeader('Content-Range')?.split('/')[1]);
    if (now >= 0 && now !== size) say(name, `changed while the app ran (${size} bytes before, ${now} now)`);
    let data = x.status === 206 || x.status === 200 ? new Uint8Array(x.response) : null;
    if (!data) { say(name, `could not be read (HTTP ${x.status}) while the app ran`); return null; }
    bus.postMessage({ fetched: data.length });
    if (x.status === 200) { if (!hashes) { keep(name, data); return null; } data = data.subarray(a, b + 1); }
    let first = null;
    for (let k = 0; k < n && k * PIECE < data.length; k++) {
      // (a copy of its own, unless it is all there is: a piece kept must not keep the others' memory)
      const part = data.length === data.buffer.byteLength && data.length <= PIECE ? data : data.slice(k * PIECE, (k + 1) * PIECE);
      if (hashes && sha256(part) !== hashes[i + k]) { bus.postMessage({ out: `pisco: ${u}: its piece ${i + k} does not have its sha256: not read\n` }); break; }
      if (k === 0) first = part;
      if (part.length === Math.min(PIECE, size - (i + k) * PIECE)) hold(key(i + k), part);   // (not one cut short)
    }
    trimPieces();
    return first;
  };
  // a file's size or kind, or a folder's listing, asked once: the server's files never change while the app runs (its
  // writes stay in rt/vfs.c's overlay), and each request blocks the app's thread for a round trip (Tag reopens its
  // textures dozens of times a second: uncached, its thread spent most of its time waiting here)
  const answers = new Map();
  const above = (name, what) => {   // (a folder of the drive above the app's root: C:\)
    const w = rootedName(name, rooted); if (!w?.holds) return null;
    return what === 'stat' ? '-2' : what === 'mtime' ? '0' : what === 'list' ? `${w.holds}/\n${w.top && ask('c:/windows', 'stat') === '-2' ? 'WINDOWS/\n' : ''}` : null;
  };
  const ask = (name, what) => {
    if (driveIndex) { const d = indexed(), p = driveName(name, folder), r = what === 'stat' ? d.stat(p) : what === 'mtime' ? d.mtime(p) : what === 'list' ? d.list(p) : what === 'link' ? d.link(p) : d.exec(p); return what === 'stat' || what === 'mtime' ? (r === -1 ? null : String(r)) : r === null ? null : String(r); }
    const key = `${what}\0${name}`;
    if (!answers.has(key)) { const u = urlOf(name); let r = null; if (!u) r = above(name, what); else { const x = new XMLHttpRequest(); x.open('GET', `${u}?${what}`, false); x.send(); if (x.status === 200) r = x.responseText; } answers.set(key, r); }
    return answers.get(key);
  };
  const host = {
    fault: (kind, a) => { const why = `${kinds[kind]}${kind === 5 ? '' : ` at 0x${BigInt.asUintN(64, a).toString(16)}`}`; bus.postMessage({ out: `pisco: ${why}\n` }); exit(120, why); },
    now_us: nowUs,
    read_file: (name, nlen, off, len, dst) => {
      const n = text(name, nlen), o = Number(off), l = Number(len), to = Number(dst);
      if (!files.has(n)) {
        const p = driveIndex ? driveName(n, folder) : null, hashes = p === null ? null : indexed().pieces(p);
        const size = p === null ? +(ask(n, 'stat') ?? 0) : hashes ? indexed().stat(p) : 0;
        if (size > PIECE) {
          const began = performance.now(), url = p === null ? () => urlOf(n) : () => fileUrl(filesAt, indexed().sha256(p)), end = Math.min(o + l, size); let k = 0;
          for (let at = o; at < end && !files.has(n);) {
            const i = Math.floor(at / PIECE), b = piece(n, url, i, Math.floor((end - 1) / PIECE), size, hashes), from = at - i * PIECE;
            if (!b) { if (files.has(n)) break; return k; }   // (files.has: the server sent the whole file)
            const m = Math.min(b.length - from, end - at); if (m <= 0) return k;
            u8().set(b.subarray(from, from + m), to + k); k += m; at += m;
          }
          if (!files.has(n)) { if (k) ahead.after(n, url, o, o + k, size, hashes, (key) => pieces.has(key), began); return k; }
        }
      }
      const f = file(n); if (!f) return 0;
      const src = f.subarray(o, o + l); u8().set(src, to); return src.length;
    },
    stat: (name, nlen) => { const r = ask(text(name, nlen), 'stat'); return r === null ? -1n : BigInt(r); },
    // a file's time, seconds since 1970 (0: none; a server that does not answer ?mtime gives none)
    mtime: (name, nlen) => { const r = ask(text(name, nlen), 'mtime'); return r === null ? -1n : /^\d+$/.test(r) ? BigInt(r) : 0n; },
    // a Linux drive's links and executable bits (tools/serve.mjs answers ?link and ?exec)
    link: (name, nlen, buf, cap) => { const r = ask(text(name, nlen), 'link'); if (r === null) return -1; const b = enc.encode(r); if (b.length > cap) return -1; u8().set(b, A(buf)); return b.length; },
    exec: (name, nlen) => { const r = ask(text(name, nlen), 'exec'); return r === null ? -1 : +r; },
    list: (name, nlen, buf, cap) => {
      const r = ask(text(name, nlen), 'list'); if (r === null) return 0;
      const b = enc.encode(r); if (buf && A(cap) >= b.length) u8().set(b, A(buf)); return b.length;
    },
    log: (p, n) => bus.postMessage({ out: `pisco: ${text(p, n)}\n` }),
    // the app's persistent storage: the page loaded it from OPFS before the app started, and saves changes there
    store_info: (i, name, cap) => { const f = store[i]; if (!f) return -1n; const b = enc.encode(f.name + '\0'); if (b.length <= cap) u8().set(b, A(name)); return BigInt(f.data.length); },
    store_read: (i, dst) => { u8().set(store[i].data, A(dst)); },
    // (the page holds a kept file's bytes itself, in memory its threads share; the app's module gets the part it reads)
    store_read_at: (i, off, len, dst) => { const at = Number(off), b = store[i].data.subarray(at, at + (len >>> 0)); u8().set(b, A(dst)); return b.length; },
    store_time: (i) => BigInt(Math.floor(store[i]?.time || 0)),   // (OPFS: when the page wrote the file; &state=: not known)
    store_save: (name, len, data, n) => bus.postMessage({ save: { name: text(name, len), data: new Uint8Array(memory.buffer, A(data), A(n)).slice() } }),
    store_remove: (name, len) => bus.postMessage({ remove: text(name, len) }),
    gpu_open: (ring) => bus.postMessage({ gpu: A(ring) }),     // the page runs the GPU back end on this ring
    audio_open: (ring) => bus.postMessage({ audio: A(ring) }), // and plays this one
    audio_dump: () => {}, // SW_AUDIO_WAV is Node's: a recording in the browser reads the ring (main.js)
    frame_dump: () => {}, // SW_DUMP_RAW is Node's: an offline render writes presented frames (run-node.mjs)
    input_open: (block) => bus.postMessage({ input: A(block) }), // and writes the keyboard and gamepad here
    win32_input_open: (ring) => bus.postMessage({ win32input: A(ring) }), // a desktop title's keyboard and mouse events (rt/windows-x86/input.c)
    android_input_open: (ring) => bus.postMessage({ androidInput: ring >>> 0 }), // a React Native app's touches, keys and text (rt/react-native/host.c)
    // the image's Steam app, when the Steam client on this computer accepts it: asked through `pisco open`'s local server
    // (docs/spec/local.md), which is why `steam` is set on a page of that server only (main.js). 0: no, whatever went wrong
    // CreateProcess of a program beside the exe: Node only (web/run-node.mjs)
    proc_spawn: () => { post({ log: 'pisco: CreateProcess: a page starts no other program' }); return -2; },
    proc_join: () => 0,
    steam_app: () => {
      const say = (s) => bus.postMessage({ out: `pisco: Steam: ${s}\n` });
      if (!steam) { say('not asked: this page is not of a PISCO on this computer, or the image names no app'); return 0; }
      try {
        const call = (method, at, token) => { const x = new XMLHttpRequest(); x.open(method, new URL(at, location.origin).href, false); if (token) x.setRequestHeader('Authorization', `Bearer ${token}`); x.send(); if (x.status !== 200) throw new Error(`${at}: ${x.status}`); return JSON.parse(x.responseText); };
        const r = call('POST', `/v1/apps/${encodeURIComponent(steam.name)}/steam`, call('GET', '/v1/token').token), yes = r.accepted === true && r.app === steam.app;
        say(`app ${steam.app}: ${yes ? 'accepted' : `no: ${r.why || 'another app answered for'}`}`); return yes ? steam.app : 0;
      } catch (e) { say(`app ${steam.app}: no: ${e.message}`); return 0; }
    },
    exit: (code) => exit(code),
  };
  // a Linux app's process (web/kernel.mjs): the page starts the workers of a fork and of an execve, and makes their
  // memory (main.js) while this process waits: a fork's copy, an execve's program's. A process that has ended, or whose
  // execve the page has taken, leaves the app's code at once (`gone`, thrown through it) and says so: then its memory
  // is the page's to give to the next process, and this worker ends rather than wait forever
  const asked = (m) => { const done = new Int32Array(new SharedArrayBuffer(4)); postMessage({ ...m, done }); Atomics.wait(done, 0, 0); return done[0] === 1; };
  if (kernel) Object.assign(host, processImports(kernel, { pid, memory: () => memory, module, ask: (m) => postMessage(m), end: () => { throw gone; },
    fork: (child) => asked({ fork: { pid: child, pages: memory.buffer.byteLength / 65536, module } }),
    exec: (what) => { if (asked({ exec: what })) throw gone; return false; },
    program: (name) => { const p = '/' + name.replace(/^c:\//i, ''); return programs && programs[p] ? { blob: programs[p] } : null; } }), pid === 1 ? { exit: host.exit } : {});
  // a new guest thread: claim an idle pooled worker (the page cannot start one for us while we block). With none idle, as
  // when an app starts more at once than the pool holds, this waits for the next one the page has ready (some 20 ms):
  // Windows refuses no thread for that, and an app may not ask twice. No lock of the app's can hold the next one up: the
  // worker that took a slot asks the page for it before it runs the app's code. When the page has answered for every slot
  // and none is ready for 10 s, it has no more to give: refused, and so are the next at once (ctl's last word) until one
  // is taken again. (A slot at 2 or 3: the page is too busy to answer yet, which is not a no. One nap counts for 100 ms
  // at most: the clock may go on while a computer sleeps.) The C library holds its lock of the thread list meanwhile, so
  // no thread ends: where only an ended thread's worker would make room, this waits in vain, and is refused
  const nap = new Int32Array(new SharedArrayBuffer(4));   // (never notified: a wait on it is a sleep)
  const spawn = (arg) => {
    const { ctl } = pool, none = ctl.length - 1;
    for (let waited = 0; ;) {
      let asked = 0;
      for (let i = 0; i < none / 4; i++) {
        const state = Atomics.compareExchange(ctl, 4 * i, 1, 3);
        if (state > 1) asked++;
        if (state !== 1) continue;
        const t = Atomics.add(tids, 0, 1);
        ctl[4 * i + 1] = t;
        if (wide) { ctl[4 * i + 2] = Number(BigInt.asUintN(32, arg)); ctl[4 * i + 3] = Number(arg >> 32n); } else ctl[4 * i + 2] = arg;
        Atomics.store(ctl, none, 0); Atomics.store(ctl, 4 * i, 2); Atomics.notify(ctl, 4 * i);
        return t;
      }
      if (Atomics.load(ctl, none)) return -6; // EAGAIN: no idle worker
      if (waited > 10000) { Atomics.store(ctl, none, 1); continue; }   // (and looks once more)
      const since = performance.now(); Atomics.wait(nap, 0, 0, 1);
      if (!asked) waited += Math.min(performance.now() - since, 100);
    }
  };
  // The page's log of long frames (&hitches=, web/gpu/stops.js) is told of each call for a file that took 1 ms or more, the
  // waits for a piece on its way and for the request alike. Nothing is wrapped without it
  if (d.hitches) for (const call of ['read_file', 'stat', 'mtime', 'list', 'link', 'exec']) {
    const f = host[call];
    host[call] = (name, nlen, ...a) => {
      const from = clock(), r = f(name, nlen, ...a), to = clock();
      if (to - from >= 1) bus.postMessage({ waited: { thread: tid, call: call === 'read_file' ? 'read' : call, name: text(name, nlen), ...(call === 'read_file' ? { at: Number(a[0]), bytes: r } : {}), from, to } });
      return r;
    };
  }
  // a wasm64 build: its pointers and sizes come as BigInts, numbers here (fault's address is the guest's)
  if (wide) for (const o of [wasi, host]) for (const [k, f] of Object.entries(o)) if (k !== 'fault') o[k] = (...a) => f(...a.map((x) => (typeof x === 'bigint' ? Number(x) : x)));
  const instance = new WebAssembly.Instance(module, { env: { memory }, wasi_snapshot_preview1: wasi, wasi: { 'thread-spawn': spawn }, host });
  try {
    if (tid === 0 && mode === 'fork') { instance.exports.rt_fork_resume(); exit(0); }
    else if (tid === 0) { instance.exports._start(); exit(0); }
    else { instance.exports.wasi_thread_start(tid, start); if (pool?.worker) bus.postMessage({ over: pool.worker }); }   // (the page ends this worker: main.js)
  } catch (err) {
    if (err === gone) { postMessage({ ended: pid }); close(); return; }
    bus.postMessage({ out: `pisco: ${err && err.stack || err}\n` }); exit(123, String(err && err.message || err));
  }
}
