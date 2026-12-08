// SPDX-License-Identifier: GPL-2.0-or-later
// One compiler of the builder (compile.mjs starts them): YoWASP's clang and wasm-ld (@yowasp/clang, one module for
// both), single-threaded, one job at a time. A module worker in a page, a worker thread in Node.
//   in:  { init: { js, modules: { name: WebAssembly.Module }, resources, base } }  YoWASP's bundle.js (its text), its
//        four modules compiled once by the build's worker, its resource headers (a tar, mounted at /usr), and the
//        files every job reads (the runtime's headers, the sysroot), as a tree { name: tree | bytes }
//   out: { ready: true, version }                                                  `clang --version`'s first line
//   in:  { id, link, argv, files, out }   argv starts with "clang"; files: the job's own inputs, merged into base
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

listen(async (m) => {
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
});
send({ started: true });
