// SPDX-License-Identifier: GPL-2.0-or-later
// A Direct3D 12 app's shaders translated in the page (backend.js `translator`), by a few workers. They and their two tools, 4.5 MB of
// WebAssembly (tools/build-dxil-wasm.sh puts them into web/dxil/), are fetched at the first shader that needs them: an app of
// another kind pays nothing.
const AT = new URL('../dxil/', import.meta.url);

// (bytes, geometry) -> a promise of { code, info }
export function dxilTranslator({ log, most = Math.max(2, Math.min(8, (navigator.hardwareConcurrency || 4) >> 1)) }) {
  const free = [], queue = [], asked = new Map(); let tools = null, made = 0, id = 0;
  const load = async (name) => { const r = await fetch(new URL(`${name}.wasm`, AT)); if (!r.ok) throw new Error(`${name}.wasm is not there (${r.status}; tools/build-dxil-wasm.sh)`); return WebAssembly.compile(await r.arrayBuffer()); };
  const begin = () => (tools ??= Promise.all([load('naga'), load('dxil-spirv')]).then(([naga, dxil]) => ({ naga, dxil }), (e) => { log(`gpu: this page cannot translate Direct3D 12's shaders: ${e.message}`); throw e; }));
  const worker = (start) => {
    const w = new Worker(new URL('dxil-worker.js', import.meta.url), { type: 'module' }); made++; w.postMessage({ start });
    w.onmessage = ({ data }) => { const a = asked.get(data.id); asked.delete(data.id); free.push(w); next(); if (data.done) a.done(data.done); else a.failed(new Error(data.error)); };
    // (a worker that cannot run at all: what it had is not translated, and nothing waits for it)
    w.onerror = (e) => { made--; for (const [k, a] of asked) if (a.w === w) { asked.delete(k); a.failed(new Error(e.message || 'the translator stopped')); } next(); };
    return w;
  };
  const next = () => {
    while (queue.length) { const w = free.pop() ?? (made < most ? worker(queue[0].start) : null); if (!w) return; const a = queue.shift(); a.w = w; asked.set(a.id, a); w.postMessage({ id: a.id, bytes: a.bytes, geometry: a.geometry }); }
  };
  return async (bytes, geometry) => { const start = await begin(); return new Promise((done, failed) => { queue.push({ id: ++id, bytes, geometry, start, done, failed }); next(); }); };
}

// What the translators are: the bytes of each script they consist of, found by their imports, and the tools' version (none:
// they are not there). A translation that is kept is good for these only
export async function translatorName(roots = ['../gpu/dxbc2wgsl.js', '../gpu/dxil-translate.js', '../gpu/dxil-wasm.js']) {
  const all = new Map(), read = async (url) => {
    if (all.has(url)) return; all.set(url, ''); const text = await (await fetch(url)).text(); all.set(url, text);
    await Promise.all([...text.matchAll(/\bfrom '(\.\.?\/[^']+)'/g)].map((m) => read(new URL(m[1], url).href)));
  };
  await Promise.all(roots.map((r) => read(new URL(r, import.meta.url).href)));
  const version = await fetch(new URL('version.txt', AT)).then((r) => (r.ok ? r.text() : ''), () => '');
  const h = await crypto.subtle.digest('SHA-256', new TextEncoder().encode([...[...all].sort(([a], [b]) => (a < b ? -1 : 1)).map(([, t]) => t), version].join('\0')));
  return [...new Uint8Array(h)].slice(0, 8).map((b) => b.toString(16).padStart(2, '0')).join('');
}
