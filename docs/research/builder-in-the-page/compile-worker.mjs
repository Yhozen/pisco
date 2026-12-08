// SPDX-License-Identifier: GPL-2.0-or-later
// One compiler of the experiment's page (page.mjs): YoWASP's clang, its files fetched and compiled once per worker,
// then one piece of lifted C at a time: { name, src, inc, cflags } in, { name, obj, s } out.
import { runClang } from '/files/1/@yowasp/clang/gen/bundle.js';

await runClang(null, {}, { fetchProgress: () => {} });
postMessage({ ready: true });
onmessage = async ({ data: { name, src, inc, cflags } }) => {
  const t = performance.now(); const err = [];
  try {
    const out = await runClang(['clang', ...cflags, '-c', name, '-o', 'out.o'], { ...inc, [name]: src }, { stdout: () => {}, stderr: (b) => b && err.push(new TextDecoder().decode(b)) });
    const obj = out['out.o'];
    postMessage({ name, obj, bytes: src.length, s: +((performance.now() - t) / 1000).toFixed(2) }, [obj.buffer]);
  } catch (e) { postMessage({ name, error: String(e) + ': ' + err.join('').slice(0, 1500) }); }
};
