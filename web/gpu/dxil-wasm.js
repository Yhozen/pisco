// SPDX-License-Identifier: GPL-2.0-or-later
// The tools dxil-translate.js asks for, as WebAssembly (tools/build-dxil-wasm.sh): dxil-spirv and naga, for a page, where the native host
// has them in its add-on. naga, dxil: the two compiled modules. A module that trapped is made anew for the next shader.
export function dxilTools({ naga, dxil }) {
  const text = new TextDecoder(), bytesOf = new TextEncoder();
  // (neither reads a file or a clock. What they print, a panic's words, is kept for the error)
  let printed = '';
  const made = (module) => {
    let x = null; const mem = () => new DataView(x.exports.memory.buffer), none = () => 8;   // (EBADF)
    const own = {
      fd_write(fd, at, n, to) { let sum = 0; const m = mem(); for (let i = 0; i < n; i++) { const p = m.getUint32(at + 8 * i, true), k = m.getUint32(at + 8 * i + 4, true); printed = (printed + text.decode(new Uint8Array(m.buffer, p, k))).slice(-2000); sum += k; } m.setUint32(to, sum, true); return 0; },
      environ_sizes_get(a, b) { mem().setUint32(a, 0, true); mem().setUint32(b, 0, true); return 0; }, environ_get: () => 0, args_sizes_get(a, b) { mem().setUint32(a, 0, true); mem().setUint32(b, 0, true); return 0; }, args_get: () => 0,
      random_get(at, n) { new Uint8Array(x.exports.memory.buffer, at, n).fill(7); return 0; }, clock_time_get(id, p, at) { mem().setBigUint64(at, 0n, true); return 0; },
      proc_exit(code) { throw new Error(`it ended with ${code}`); }, sched_yield: () => 0,
    };
    x = new WebAssembly.Instance(module, { wasi_snapshot_preview1: new Proxy(own, { get: (o, k) => o[k] ?? none }) }); x.exports._initialize?.(); return x;
  };
  let n = null, d = null;
  const safely = (name, f, again) => { printed = ''; try { return f(); } catch (e) { if (e instanceof WebAssembly.RuntimeError || /it ended with/.test(e.message)) { again(); throw new Error(`${name}: ${printed.trim().split('\n')[0] || e.message}`); } throw e; } };
  const spirvNow = (container, entry) => safely('dxil-spirv', () => {
    const { exports: x } = (d ??= made(dxil)), at = x.malloc(container.length), name = entry ? bytesOf.encode(`${entry}\0`) : null, e = name ? x.malloc(name.length) : 0, a = x.malloc(16);
    new Uint8Array(x.memory.buffer).set(container, at); if (name) new Uint8Array(x.memory.buffer).set(name, e);
    x.pisco_dxil2spv_wasm(at, container.length, e, a);
    const [words, count, said, len] = new Uint32Array(x.memory.buffer, a, 4), json = text.decode(new Uint8Array(x.memory.buffer, said, len)), bytes = words ? new Uint8Array(x.memory.buffer, words, 4 * count).slice() : null;
    x.free(at); if (e) x.free(e); x.free(a);
    if (!bytes) throw new Error(`dxil-spirv: ${json}`); return { bytes, json: JSON.parse(json) };
  }, () => { d = null; });
  const asked = (which, bytes) => safely('naga', () => {
    const { exports: x } = (n ??= made(naga)), at = x.take(bytes.length); new Uint8Array(x.memory.buffer).set(bytes, at); const ok = x[which](at, bytes.length), s = text.decode(new Uint8Array(x.memory.buffer, x.said(), x.said_len()));
    if (!ok) throw new Error(`naga: ${s}`); return s;
  }, () => { n = null; });
  return { spirvNow, spirv: async (c, e) => spirvNow(c, e), wgsl: async (b) => asked('wgsl_of', b), check: async (t) => { asked('wgsl_check', bytesOf.encode(t)); } };
}
