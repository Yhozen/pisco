// SPDX-License-Identifier: GPL-2.0-or-later
// One compiler of the builder (compile.mjs starts them), single-threaded, one job at a time. A module worker in a
// page, a worker thread in Node. Of two kinds, as the bundle's `compiler` says:
//   clang-wasm  clang and lld from wasi-sdk 34's own LLVM (tools/build-clang-wasm.sh, BP4), one module run as a plain
//               WASI command (wasi.mjs, as pisco.wasm is): argv[0] /wasi-sdk/bin/clang, so it reads wasi-sdk's
//               bin/clang.cfg and lib/clang/23/include from the sysroot's tree as wasi-sdk's own clang does; the job's
//               folder given by -working-directory (WASI has none); a link as `clang -###`, then the wasm-ld line it
//               prints run by the same module (argv[0] /wasi-sdk/bin/wasm-ld)
//   yowasp      YoWASP's clang and wasm-ld (@yowasp/clang, one module for both, its own API)
//   in:  { init: { module, base } }                     clang-wasm: the module, compiled once by the build's worker
//   in:  { init: { js, modules: { name: WebAssembly.Module }, resources, base } }  yowasp: its bundle.js (its text),
//        its four modules compiled once by the build's worker, its resource headers (a tar, mounted at /usr)
//        base (both): the files every job reads (the runtime's headers, the sysroot), as a tree { name: tree | bytes }
//   out: { ready: true, version }                                                  `clang --version`'s first line
//   in:  { id, link, argv, files, out, cwd }   argv starts with "clang" (yowasp) or wasi-sdk's clang's path
//        (clang-wasm); files: the job's own inputs, merged into base; cwd: the folder the job runs in, or null
//   out: { id, ok, out, log, s }          out: the bytes written at `out`; log: what it printed
const node = typeof process === 'object' && process.release?.name === 'node';
const port = node ? (await import('node:worker_threads')).parentPort : self;
const send = (m, t) => port.postMessage(m, t);
const listen = (f) => (node ? port.on('message', f) : port.addEventListener('message', (e) => f(e.data)));

let runLLVM, runClang, base, builtins;
const utf8 = new TextDecoder();

// YoWASP's bundle fetches its modules and its resource tar next to itself (import.meta.url). Here they were sent:
// its text is loaded with that URL replaced, and the fetches it makes are answered from what was sent
async function load({ js, modules, resources }) {
  const at = 'https://pisco-builder.invalid/yowasp/';
  const fetch0 = globalThis.fetch, compile0 = WebAssembly.compileStreaming;
  globalThis.fetch = async (url, o) => {
    const u = String(url);
    if (!u.startsWith(at)) return fetch0(url, o);
    const name = u.slice(at.length);
    if (modules[name]) return new Response(new Uint8Array(0), { headers: { 'x-pisco-module': name } });
    if (name === 'llvm-resources.tar') return new Response(resources);
    return new Response(null, { status: 404 });
  };
  WebAssembly.compileStreaming = async (r) => {
    const res = await r, name = res.headers?.get('x-pisco-module');
    return name ? modules[name] : compile0.call(WebAssembly, res);
  };
  const text = js.replaceAll('import.meta.url', JSON.stringify(at));
  const url = node ? `data:text/javascript;base64,${Buffer.from(text).toString('base64')}` : URL.createObjectURL(new Blob([text], { type: 'text/javascript' }));
  ({ runLLVM, runClang } = await import(url));
  await runLLVM(null, {}, { fetchProgress: () => {} });   // the modules and the resources, taken now
}

// a tree with another merged into it (the second's files win); the folders on the way are copied, not changed
function merge(a, b) {
  const r = { ...a };
  for (const [k, v] of Object.entries(b)) r[k] = v instanceof Uint8Array || typeof r[k] !== 'object' || r[k] instanceof Uint8Array ? v : merge(r[k], v);
  return r;
}
function at(tree, path) {
  let n = tree;
  for (const x of path.split('/').filter(Boolean)) { n = n?.[x]; if (n === undefined) return null; }
  return n;
}
function place(tree, path, data) {
  const p = path.split('/').filter(Boolean), name = p.pop(); let n = tree;
  for (const x of p) n = n[x] = n[x] && !(n[x] instanceof Uint8Array) ? { ...n[x] } : {};
  n[name] = data;
}
// the lines clang -### prints: each command's arguments
function commands(text) {
  return text.split('\n').filter((l) => l.startsWith(' "')).map((l) => [...l.matchAll(/ (?:([^ "]+)|"((?:[^"\\]|\\.)*)")/g)].map((m) => m[1] ?? m[2].replace(/\\(.)/g, '$1')));
}

// ---- clang-wasm: the module as a WASI command over the files in memory ----
let wasm = null;
async function wasmInit(init) {
  const w = await import('./wasi.mjs');
  // readlink of a file that is not a link: EINVAL, as an OS says (the shim says ENOTSUP, so realpath fails and clang,
  // not knowing its own path, finds neither clang.cfg nor its headers). Only in this worker: pisco.wasm's runs keep
  // the shim as it is
  const { PreopenDirectory, OpenDirectory } = await import('../third_party/browser_wasi_shim/index.js');
  for (const C of [OpenDirectory, PreopenDirectory]) C.prototype.path_readlink = function (p) { return { ret: w.lookup(this.dir, p) ? 28 : 44, data: null }; };
  // a tree { name: tree | bytes } as the shim's folders
  const dir = (t) => { const d = w.tree(); for (const [k, v] of Object.entries(t)) d.contents.set(k, v instanceof Uint8Array ? new w.File(v, { readonly: true }) : dir(v)); return d; };
  wasm = { w, module: init.module, dir, base: Object.fromEntries(Object.entries(init.base).map(([k, v]) => [`/${k}`, dir(v)])) };
  // the programs' own paths, as files (empty): clang finds its folder, so its clang.cfg and its headers, from argv[0]
  // only when that is a file, as natively
  for (const p of ['bin/clang', 'bin/clang++', 'bin/wasm-ld']) if (!w.lookup(wasm.base['/wasi-sdk'], p)) w.put(wasm.base['/wasi-sdk'], p, new Uint8Array(0));
  const r = await w.run(wasm.module, { args: ['/wasi-sdk/bin/clang', '--version'], preopens: wasm.base });
  return utf8.decode(r.stdout).split('\n')[0];
}
async function wasmJob(m, log) {
  const { w } = wasm;
  // the job's own files at /pisco-build (what it writes lands there too); the kit's and the sysroot's, shared
  const own = m.files['pisco-build'] && !(m.files['pisco-build'] instanceof Uint8Array) ? m.files['pisco-build'] : {};
  const build = wasm.dir(own);
  for (const [, n] of w.walk(build)) if (n instanceof w.File) n.readonly = false;
  const preopens = { ...wasm.base, '/pisco-build': build };
  const abs = (p) => (p.startsWith('/') ? p : `${m.cwd}/${p}`);
  // (the folder the output goes in: the job's tree holds only its inputs)
  const outAt = abs(m.out);
  if (!outAt.startsWith('/pisco-build/')) throw new Error(`${outAt}: not below /pisco-build`);
  w.mkdirs(build, outAt.slice('/pisco-build/'.length).split('/').slice(0, -1).join('/'));
  const exec = async (argv) => {
    // (clang is told the job's folder; the output's path is given whole)
    const a = [...argv], o = a.indexOf('-o');
    if (o > 0) a[o + 1] = abs(a[o + 1]);
    if (m.cwd && /\/clang(\+\+)?$/.test(a[0])) a.splice(1, 0, `-working-directory=${m.cwd}`);
    return w.run(wasm.module, { args: a, preopens });
  };
  const say = (r) => { const t = utf8.decode(w.concat([r.stdout, r.stderr])); if (t) log.push(t); };
  if (m.link) {
    const r = await exec([m.argv[0], '-###', ...m.argv.slice(1)]);
    const line = commands(utf8.decode(r.stderr)).pop();
    if (r.code !== 0 || !line || !/(^|\/)wasm-ld$/.test(line[0])) throw new Error(`clang -### gave no wasm-ld line:\n${utf8.decode(r.stderr)}`);
    log.push(`wasm-ld ${line.slice(1).join(' ')}\n`);
    const l = await exec(line); say(l);
    if (l.code !== 0) throw Object.assign(new Error('wasm-ld'), { code: l.code });
  } else {
    const r = await exec(m.argv); say(r);
    if (r.code !== 0) throw Object.assign(new Error('clang'), { code: r.code });
  }
  const n = w.lookup(build, outAt.slice('/pisco-build/'.length));
  if (!(n instanceof w.File)) throw new Error(`${outAt}: not written`);
  return n.data.slice();
}

// { exit: true } (node.mjs): the thread ends once the job it has is done, not in the middle of it
let current = Promise.resolve();
listen((m) => {
  if (m.exit) { current.then(() => (node ? process.exit(0) : self.close())); return; }
  current = current.then(() => handle(m), () => handle(m));
});
async function handle(m) {
  if (m.init?.module) {
    send({ ready: true, version: await wasmInit(m.init) });
    return;
  }
  if (wasm && m.argv) {
    const t = performance.now(), log = [];
    try {
      const out = await wasmJob(m, log);
      send({ id: m.id, ok: true, out, log: log.join(''), s: (performance.now() - t) / 1000 }, [out.buffer]);
    } catch (e) {
      send({ id: m.id, ok: false, log: log.join('') + (e.code === undefined ? String(e.stack || e) : `exit ${e.code}`), s: (performance.now() - t) / 1000 });
    }
    return;
  }
  if (m.init) {
    await load(m.init); base = m.init.base; builtins = m.init.builtins;
    const out = [];
    await runLLVM(['clang', '--version'], {}, { stdout: (b) => b && out.push(utf8.decode(b)), stderr: () => {}, decodeASCII: false });
    send({ ready: true, version: out.join('').split('\n')[0] });
    return;
  }
  const t = performance.now(), log = [];
  const say = (b) => { if (b) log.push(utf8.decode(b)); };
  const opts = { stdout: say, stderr: say, decodeASCII: false };
  try {
    let files = merge(base, m.files), result;
    if (m.link) {
      // the driver says what it would run; that wasm-ld line is run, with compiler-rt's builtins where it looks
      const said = [];
      await runLLVM(['clang', '-###', ...m.argv.slice(1)], files, { stdout: () => {}, stderr: (b) => b && said.push(utf8.decode(b)), decodeASCII: false });
      const line = commands(said.join('')).pop();
      if (!line || !/(^|\/)wasm-ld$/.test(line[0])) throw new Error(`clang -### gave no wasm-ld line:\n${said.join('')}`);
      // (YoWASP's own resources are at /usr, over anything placed there: its builtins are named where they are)
      for (let i = 1; i < line.length; i++) if (line[i].endsWith('/libclang_rt.builtins.a') && !at(files, line[i])) line[i] = `/${builtins}`;
      log.push(`wasm-ld ${line.slice(1).join(' ')}\n`);
      result = await runLLVM(['wasm-ld', ...line.slice(1)], files, opts);
    } else result = await runClang(m.argv, files, opts);
    const written = at(result, m.out);
    if (!(written instanceof Uint8Array)) throw new Error(`${m.out}: not written`);
    const out = written.slice();
    send({ id: m.id, ok: true, out, log: log.join(''), s: (performance.now() - t) / 1000 }, [out.buffer]);
  } catch (e) {
    send({ id: m.id, ok: false, log: log.join('') + (e.code === undefined ? String(e.stack || e) : `exit ${e.code}`), s: (performance.now() - t) / 1000 });
  }
}
send({ started: true });
