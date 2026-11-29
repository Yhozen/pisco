// SPDX-License-Identifier: GPL-2.0-or-later
// A fallback for a server (or a proxy in front of it) that drops the cross-origin isolation headers: this service
// worker gives every response of the page it controls Cross-Origin-Opener-Policy and Cross-Origin-Embedder-Policy, so
// that the page is isolated and has shared memory (web/browser/support.js registers it, once, when it is needed)
self.addEventListener('install', () => self.skipWaiting());
self.addEventListener('activate', (e) => e.waitUntil(self.clients.claim()));
self.addEventListener('fetch', (e) => {
  const r = e.request;
  if (r.cache === 'only-if-cached' && r.mode !== 'same-origin') return;
  e.respondWith(fetch(r).then((res) => {
    if (res.status === 0) return res;   // (an opaque response: as it is)
    const h = new Headers(res.headers);
    h.set('Cross-Origin-Opener-Policy', 'same-origin'); h.set('Cross-Origin-Embedder-Policy', 'require-corp');
    if (!h.has('Cross-Origin-Resource-Policy')) h.set('Cross-Origin-Resource-Policy', 'same-origin');
    return new Response(res.body, { status: res.status, statusText: res.statusText, headers: h });
  }));
});
