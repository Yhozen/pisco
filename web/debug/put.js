// SPDX-License-Identifier: GPL-2.0-or-later
// One file of a debug run to one place, and what the place's answer means (cloud/README.md, "Debug runs"). For Node and the page.
//   kept     201, or 200: a file of this name was there and stays as it was (the first answer was lost)
//   later    429, 503, 408, any other 5xx, or no answer: it is asked again, after `wait` seconds when the place said how long
//   refused  any other answer: it is never asked again
// A place that sends elsewhere (301, 307, a network that wants a sign-in first) is asked later: a file goes to the address it
// was given and no other, and what such a network answers says nothing of the place.
import { MOST, addressOf, placeOf } from './names.js';

// `place`: { url, key } (a url without its last slash; '' for the page's own server). `at`: { run, kind, name }
// `within`: the ms the whole of it may take (30 s, and a second more for each 64 KiB: a slow line still sends a large file)
// `keepalive`: the request outlives the page that made it (a page that is being left; 64 KiB at most, the browser's rule)
export async function put(place, at, bytes, { fetch = globalThis.fetch, within = 30_000 + Math.ceil((bytes.byteLength ?? bytes.size ?? 0) / 65536) * 1000, keepalive = false } = {}) {
  // (what no place takes is not sent: a place answers such a request before it has read it, which a sender sees as a broken line)
  if (!placeOf(addressOf(at))) return { refused: 404 }; if ((bytes.byteLength ?? bytes.size ?? 0) > MOST[at.kind]) return { refused: 413 };
  let r;
  try {
    r = await fetch(place.url + addressOf(at), { method: 'PUT', body: bytes, headers: place.key ? { authorization: `Bearer ${place.key}` } : {}, redirect: 'manual', ...(keepalive ? { keepalive: true } : { signal: AbortSignal.timeout(within) }) });
    await r.arrayBuffer().catch(() => {});   // (the answer read to its end, so that the connection is used again)
  } catch (e) { return { later: true, wait: null, why: e.cause?.code ?? e.cause?.message ?? e.name }; }
  if (r.status === 201 || r.status === 200) return { kept: true, there: r.status === 200 };
  if (r.status === 0 || (r.status >= 300 && r.status < 400)) return { later: true, wait: null, why: 'it sends elsewhere' };   // (0: what a page is told of a redirect)
  if (r.status === 429 || r.status === 408 || r.status >= 500) { const s = Number(r.headers.get('retry-after')); return { later: true, wait: s > 0 ? s : null, why: `${r.status}` }; }
  return { refused: r.status };
}
