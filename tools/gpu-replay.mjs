// SPDX-License-Identifier: GPL-2.0-or-later
// Draws a GPU capture again (web/gpu/capture.js; an app run with SW_GPU_CAPTURE=<folder under out/>) and says, for
// each of its frames, how long the back end took, what it sent to the GPU, the pipelines it made and the draws:
//   node tools/gpu-replay.mjs <capture folder>            the null back end, in Node (SW_GPU_TRACE=<file>: its trace,
//                                                          as for an app; SW_GPU_VERIFY=1 as for an app)
//   node tools/gpu-replay.mjs --chrome <capture folder>   the page's back end in headless Chrome, SwiftShader (GPU=host:
//                                                          the machine's GPU), through tools/run-chrome.mjs, and the
//                                                          last frame read back: <capture folder>/shots/gpu-replay.png
// A capture holds the app's data: it stays under out/, as do the pictures of it.
import fs from 'node:fs'; import path from 'node:path'; import { spawn } from 'node:child_process';
import { startNull } from '../web/gpu/null.js';
import { replay, replayMemory } from '../web/gpu/replay.js';
import { leave } from '../web/leave.mjs';

const args = process.argv.slice(2), chrome = args.includes('--chrome'), dir = args.find((a) => !a.startsWith('--'));
if (!dir || !fs.existsSync(path.join(dir, 'capture.json'))) { console.error('usage: node tools/gpu-replay.mjs [--chrome] <capture folder> (one with capture.json and gpu.cap)'); process.exit(2); }
if (chrome) {
  const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');
  spawn(process.execPath, [path.join(root, 'tools/run-chrome.mjs'), dir], { stdio: 'inherit' }).on('exit', (code) => process.exit(code ?? 1));
} else {
  const meta = JSON.parse(fs.readFileSync(path.join(dir, 'capture.json'), 'utf8')), file = fs.readFileSync(path.join(dir, 'gpu.cap'));
  const data = new Uint8Array(file.buffer, file.byteOffset, file.byteLength);
  const { memory, ring } = replayMemory(meta);
  const gpu = startNull(memory, ring, { log: (s) => console.log(s), wide: meta.wide });
  console.log(`replay: ${meta.captured} frame${meta.captured === 1 ? '' : 's'} after present ${meta.from}, captured by the ${meta.host} host; ${(data.length / 1048576).toFixed(1)} MiB; the null back end`);
  const frames = []; let t = 0, pipes = 0, draws = 0, before = 0;
  const mark = () => { t = performance.now(); pipes = gpu.pipelines; draws = gpu.draws; };
  await replay({ memory, ring, data, limit: 60, onWindow: async () => { before = gpu.pipelines; mark(); }, onPresent: async (inWindow) => {
    if (!inWindow) return;
    const f = gpu.sentStats.last || { bytes: 0, writes: 0 }, ms = performance.now() - t;
    frames.push({ ms, bytes: f.bytes, writes: f.writes, pipelines: gpu.pipelines - pipes, draws: gpu.draws - draws });
    console.log(`replay frame ${frames.length}: ${ms.toFixed(1)} ms, sent ${(f.bytes / 1024).toFixed(1)} KiB in ${f.writes} writes, ${gpu.pipelines - pipes} pipelines made, ${gpu.draws - draws} draws`);
    mark();
  } });
  const sum = (k) => frames.reduce((n, f) => n + f[k], 0), ms = frames.map((f) => f.ms).sort((a, b) => a - b);
  console.log(`replay: ${frames.length} frames, ${ms.length ? ms[ms.length >> 1].toFixed(1) : 0} ms a frame (median), sent ${(sum('bytes') / 1024 / Math.max(1, frames.length)).toFixed(1)} KiB a frame, ${sum('pipelines')} pipelines made (${before} before the window), ${sum('draws')} draws; ${gpu.errors} records inconsistent${gpu.verifyMissed ? `, ${gpu.verifyMissed} writes not reported` : ''}; no picture (the null back end draws nothing: --chrome)`);
  leave(gpu.errors || frames.length !== meta.captured ? 1 : 0);
}
