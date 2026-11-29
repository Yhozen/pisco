// SPDX-License-Identifier: GPL-2.0-or-later
// What the page needs of the browser, asked before anything is fetched, and said plainly when it is missing:
//   cross-origin isolation (COOP and COEP headers, on HTTPS or localhost): without it no SharedArrayBuffer;
//   a shared WebAssembly memory as large as the app asks for (a phone may refuse a 4 GiB maximum);
//   JSPI (WebAssembly.Suspending, WebAssembly.promising): a machine's tasks each on a stack of its own (rt/microvm-x64)
// and the memory itself: sharedMemory() makes it with the largest maximum the browser gives, down from what is asked.
import { el } from './ui.js';

// a page served without the isolation headers (a proxy dropped them): web/browser/coi-sw.js adds them, and the page is
// loaded again once under it. True when that reload is coming
export async function isolate() {
  if (window.crossOriginIsolated || !window.isSecureContext || !navigator.serviceWorker || new URLSearchParams(location.search).get('coi') === '0') return false;
  if (sessionStorage.getItem('pisco-coi')) return false;   // (tried once in this tab: the problems are said instead)
  sessionStorage.setItem('pisco-coi', '1');
  await navigator.serviceWorker.register(new URL('coi-sw.js', import.meta.url), { scope: new URL('./', import.meta.url).pathname });
  await navigator.serviceWorker.ready; location.reload(); return true;
}
export function problems({ jspi = true } = {}) {
  const p = [];
  if (!window.isSecureContext) p.push(`this page is not a secure context (${location.protocol}//${location.host}): shared memory needs HTTPS, or localhost`);
  else if (!window.crossOriginIsolated) p.push('this page is not cross-origin isolated (the Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy headers): shared memory is unavailable');
  if (typeof SharedArrayBuffer === 'undefined') p.push('this browser gives no SharedArrayBuffer here');
  if (typeof WebAssembly === 'undefined') p.push('this browser has no WebAssembly');
  else if (jspi && !('Suspending' in WebAssembly && 'promising' in WebAssembly)) p.push("this browser has no JSPI (WebAssembly's JavaScript Promise Integration): Chrome or Edge 137 and later, on a computer or on Android, have it; Safari and Firefox do not yet");
  return p;
}
// the shared memory, its maximum the first of `wants` (wasm pages of 64 KiB) the browser gives: what was given, and what was refused
export function sharedMemory(initial, wants) {
  const refused = [];
  for (const maximum of [...new Set(wants.filter((w) => w >= initial))].sort((a, b) => b - a)) {
    try { return { memory: new WebAssembly.Memory({ initial, maximum, shared: true }), maximum, refused }; } catch (e) { refused.push(`${maximum >> 4} MiB: ${e.message}`); }
  }
  throw new Error(`no shared memory of ${initial >> 4} MiB or more: ${refused.join('; ')}`);
}
export function explain(list, where = document.body) {
  where.append(el('div', { style: 'position:fixed;inset:0;display:flex;align-items:center;justify-content:center;background:#111;z-index:30;font:15px/1.5 system-ui,sans-serif;color:#dde' },
    el('div', { style: 'max-width:34em;padding:1.5em;border:1px solid #855;border-radius:10px;background:#1c1c24' },
      el('h2', { textContent: 'This browser cannot run this app here', style: 'margin:0 0 .5em;color:#fbb;font-size:19px' }),
      el('ul', { style: 'padding-left:1.2em;margin:0' }, ...list.map((t) => el('li', { textContent: t }))),
      el('p', { textContent: `${navigator.userAgent}`, style: 'color:#778;font-size:11px;margin:.8em 0 0' }))));
}
