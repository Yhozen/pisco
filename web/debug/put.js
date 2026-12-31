// SPDX-License-Identifier: GPL-2.0-or-later
// One file of a debug run to one place, and what the place's answer means (cloud/README.md, "Debug runs"). For Node and the page.
//   kept     201, or 200: a file of this name was there and stays as it was (the first answer was lost)
//   later    429, 503, 408, any other 5xx, or no answer: it is asked again, after `wait` seconds when the place said how long
//   refused  any other answer: it is never asked again
import { addressOf } from './names.js';

// `place`: { url, key } (a url without its last slash; '' for the page's own server). `at`: { run, kind, name }
export async function put(place, at, bytes, { fetch = globalThis.fetch, within = 30_000 } = {}) {
  let r;
  try {
    r = await fetch(place.url + addressOf(at), { method: 'PUT', body: bytes, headers: place.key ? { authorization: `Bearer ${place.key}` } : {}, signal: AbortSignal.timeout(within) });
    await r.arrayBuffer().catch(() => {});   // (the answer read to its end, so that the connection is used again)
  } catch (e) { return { later: true, wait: null, why: e.cause?.code ?? e.cause?.message ?? e.name }; }
  if (r.status === 201 || r.status === 200) return { kept: true, there: r.status === 200 };
  if (r.status === 429 || r.status === 408 || r.status >= 500) { const s = Number(r.headers.get('retry-after')); return { later: true, wait: s > 0 ? s : null, why: `${r.status}` }; }
  return { refused: r.status };
}
