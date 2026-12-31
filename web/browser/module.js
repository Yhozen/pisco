// SPDX-License-Identifier: GPL-2.0-or-later
// Compiles the app's module, in a worker of its own, and hands it to the app's threads. The page's main thread, which draws,
// never holds it: at each full garbage collection V8 goes through all the compiled code of the modules a thread holds, and
// Gothic 1 Remake's cost it 38 ms each time (docs/gothic.md, "In the browser").
let module = null;
if (typeof document === 'undefined') onmessage = async (e) => {   // (the page loads this file too, for what is below)
  const { bytes, to, back } = e.data;
  if (to) { to.postMessage(module); return; }   // (a thread's port: worker.js)
  if (back) { postMessage({ module }); return; }   // (a Linux app: the page starts its processes with it)
  try { module = await WebAssembly.compile(bytes); } catch (err) { postMessage({ error: err.message }); return; }
  postMessage({ exports: WebAssembly.Module.exports(module).filter((x) => x.name === 'rt_fork_resume').map((x) => x.name) });
};
// Page side: { forks, whole(), send(worker, message) }. `bytes` (an ArrayBuffer) is given away
export async function compileApart(bytes) {
  const w = new Worker(new URL('module.js', import.meta.url), { type: 'module' });
  const asked = (m, list) => new Promise((r, no) => { w.onmessage = (e) => (e.data.error ? no(new Error(e.data.error)) : r(e.data)); w.onerror = (e) => no(new Error(e.message || 'the module could not be compiled')); w.postMessage(m, list); });
  const { exports } = await asked({ bytes }, [bytes]);
  return { forks: exports.length > 0, whole: async () => (await asked({ back: true })).module,
    send(worker, message) { const { port1, port2 } = new MessageChannel(); w.postMessage({ to: port1 }, [port1]); worker.postMessage({ ...message, from: port2 }, [port2]); } };
}
