// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/drawcost/replay.mjs <capture folder> [--noted] [--rounds N] [--web <another tree's web>]: the page's back end (web/gpu/backend.js)
// draws a GPU capture again in Node, over tests/drawcost/device.mjs. One line of JSON: the capture's frames' times (ms;
// the back end's own work, its first frames with the code not yet compiled), the draws, the bindings found as a draw
// before found them (again) and those worked out, the calls the device was asked, and with --noted the hash of all of
// them (the first round's).
import fs from 'node:fs'; import path from 'node:path'; import { fileURLToPath, pathToFileURL } from 'node:url';
import { countingDevice, pageGlobals } from './device.mjs';
const args = process.argv.slice(2), of = args.includes('--web') ? args.splice(args.indexOf('--web'), 2)[1] : fileURLToPath(new URL('../../web', import.meta.url)), from = (f) => import(pathToFileURL(path.resolve(of, f)).href);
const { startBackend } = await from('gpu/backend.js'), { replay, replayMemory } = await from('gpu/replay.js');
const dir = args.find((a) => !a.startsWith('--') && !/^\d+$/.test(a));
const rounds = +(args[args.indexOf('--rounds') + 1] || 1) || 1, noted = args.includes('--noted');
pageGlobals();
// (a wait of a few ms, as joined.js's before it sends what it holds, ends with the frame: two runs then ask for the same in the same order)
const short = new Map(), { setTimeout: later, clearTimeout: never } = globalThis; let shorts = 0;
globalThis.setTimeout = (f, ms = 0, ...a) => { if (ms > 16) return later(f, ms, ...a); const id = `short ${++shorts}`; short.set(id, () => f(...a)); return id; };
globalThis.clearTimeout = (id) => (short.delete(id) ? undefined : never(id));
const due = () => { for (const [id, f] of [...short]) { short.delete(id); f(); } };
const meta = JSON.parse(fs.readFileSync(path.join(dir, 'capture.json'), 'utf8')), file = fs.readFileSync(path.join(dir, 'gpu.cap'));
const data = new Uint8Array(file.buffer, file.byteOffset, file.byteLength);
const out = { frames: [], draws: 0, again: 0, worked: 0, errors: 0 };
let calls, trace, bytes;
for (let r = 0; r < rounds; r++) {
  const { memory, ring } = replayMemory(meta), d = countingDevice({ noted: noted && r === 0 }); if (r === 0) ({ calls, trace, bytes } = d);
  const s = await startBackend({ memory, ring, wide: meta.wide, device: d.device, canvas: d.canvas(), dir: dir + '/', log: () => {},
    fetchFile: async () => new Response('', { status: 404 }) });
  let t = 0;
  await replay({ memory, ring, data, onWindow: async () => { t = performance.now(); }, onPresent: async (inWindow) => { due(); if (inWindow) { out.frames.push(+(performance.now() - t).toFixed(2)); t = performance.now(); } } });
  due(); await s.settled?.(); due();
  if (r === 0) { out.draws = s.draws; out.again = s.bindings.again; out.worked = s.bindings.worked; out.errors = s.errors?.count ?? 0; }
}
out.calls = Object.fromEntries(calls); out.bytes = bytes; if (noted) { out.hash = trace.hash.toString(16); out.noted = trace.n; }
console.log(JSON.stringify(out));
process.exit(0);
