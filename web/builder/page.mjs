// SPDX-License-Identifier: GPL-2.0-or-later
// The builder's own page (index.html): one build worker (build.mjs) a build, its events shown and printed.
// window.builderFile(path) reads a file the builder kept (below OPFS's pisco-build/), as base64: the tests take the
// image from there.
const q = new URLSearchParams(location.search);
const $ = (id) => document.getElementById(id);
// (beside this page and nowhere else: its compiler is code, run as this address's own)
const bundle = new URL('../builder.json', location.href).href;
const say = (s) => { $('log').textContent += s + '\n'; };
const json = await (await fetch(bundle, { cache: 'no-cache' })).json();
for (const { name: a } of json.apps) $('app').append(new Option(a, a, a === q.get('app'), a === q.get('app')));
let worker = null;
const ok = crossOriginIsolated && 'storage' in navigator && 'getDirectory' in navigator.storage;
if (!ok) say('This browser cannot build here: it needs OPFS, module workers and cross-origin isolation.');
$('go').disabled = !ok;

async function start(input) {
  if (worker) return;
  navigator.storage.persist?.().catch(() => {});   // (asked, not waited for: Firefox asks the person, and waits for them)
  worker = new Worker(new URL('./build.mjs', import.meta.url), { type: 'module' });
  $('go').disabled = true; $('stop').disabled = false;
  worker.onmessage = ({ data: e }) => {
    console.log('BUILD ' + JSON.stringify(e));
    if (e.event !== 'progress') say(e.event === 'step' ? `${e.text}...` : e.event === 'log' ? `  ${e.text}` : JSON.stringify(e));
    if (e.event === 'job') { worker.terminate(); worker = null; $('go').disabled = false; $('stop').disabled = true; }
  };
  worker.onerror = (e) => { console.log('BUILD ' + JSON.stringify({ event: 'error', message: e.message })); say(`error: ${e.message}`); };
  worker.postMessage({ start: { app: $('app').value, bundle, inputs: { [input.id]: input.bytes }, jobs: +q.get('jobs') || undefined, stopAfter: +q.get('stop-after') || undefined } });
}
// the recipe's first input is the file given (the apps a page builds have one)
const inputId = () => { const i = json.apps.find((a) => a.name === $('app').value).inputs[0]; return i.id ?? i; };
$('go').onclick = async () => { const f = $('file').files[0]; if (f) start({ id: q.get('input-id') || inputId(), bytes: new Uint8Array(await f.arrayBuffer()) }); };
// Stop: the worker ends, and its compilers with it; what was kept is kept, and the next build goes on from there
// (asked first, so that the build says it ended; ended after 10 s if it has not)
$('stop').onclick = () => {
  const w = worker; if (!w) return;
  w.postMessage({ stop: true }); say('stopping');
  setTimeout(() => { if (worker === w) { w.terminate(); worker = null; say('stopped'); $('go').disabled = false; $('stop').disabled = true; } }, 10000);
};

window.builderFile = async (path) => {
  let d = await (await navigator.storage.getDirectory()).getDirectoryHandle('pisco-build');
  const p = path.split('/'); const name = p.pop();
  for (const x of p) d = await d.getDirectoryHandle(x);
  const b = new Uint8Array(await (await (await d.getFileHandle(name)).getFile()).arrayBuffer());
  let s = ''; for (let i = 0; i < b.length; i += 32768) s += String.fromCharCode(...b.subarray(i, i + 32768));
  return btoa(s);
};
if (q.get('auto') && q.get('input')) {
  const b = new Uint8Array(await (await fetch(q.get('input'))).arrayBuffer());
  start({ id: q.get('input-id') || inputId(), bytes: b });
}
