// SPDX-License-Identifier: GPL-2.0-or-later
// A debug run (SW_DEBUG_RUN=<folder>, docs/debug-runs.md): how an app ran on the native host, as files. For development only:
// without the variable nothing here is loaded. It opens no connection: what is written, a launcher may send. The recorder is
// web/debug/record.js, which a page has too; here its files are written to the folder, as the debug Worker names them
// (cloud/README.md, "Debug runs"), with what Node knows of its process and of the computer.
// A file has its name once it is whole. What goes wrong here is said once and ends the recording, never the app.
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path'; import zlib from 'node:zlib'; import { promisify } from 'node:util';
import { maskAll, maskFor, maskIn, recorder, tagsOf, tenths } from '../debug/record.js';
export { maskFor, tagsOf };

const gzip = promisify(zlib.gzip);
// (the runtime's variables a run keeps as its settings)
const SETTINGS = ['SW_GPU_BACKEND', 'SW_GPU_NAME', 'SW_GPU_RAYS', 'SW_GPU_HITCHES', 'SW_GPU_LOAD', 'SW_WINDOW', 'SW_DISPLAY', 'SW_CLOCK', 'SW_PACE', 'SW_ENVIRON'];

// Text without who the person is (record.js), with the names of this computer: its user, the user's home folder, the computer
const mine = () => { try { return { home: os.homedir(), user: os.userInfo().username, host: os.hostname() }; } catch { return {}; } };
export const masked = maskFor(mine());
export const maskedAll = maskAll(masked), maskedIn = maskIn(maskedAll);

export const settingsOf = (env) => Object.fromEntries(SETTINGS.filter((k) => env[k] !== undefined).map((k) => [k, env[k]]));
// The computer, as a run says it: no name of it, and nobody's
export const computer = () => ({ system: process.platform, release: os.release(), arch: process.arch, processor: os.cpus()[0]?.model ?? null, threads: os.cpus().length, memory: os.totalmem(), load: os.loadavg()[0], node: process.version });

// `about`: what is started ({ app, args }); `env`: the runtime's variables. Throws for a folder with a run in it, and for tags that are none
export function openRun({ folder, about, env = {}, say, now = () => performance.now(), every, most }) {
  const tags = tagsOf(env.SW_DEBUG_TAGS), at = path.resolve(folder), samples = path.join(at, 'samples'), files = path.join(at, 'files');
  if (fs.existsSync(path.join(files, 'start.json'))) throw new Error(`SW_DEBUG_RUN: ${folder} has a run in it already`);
  fs.mkdirSync(samples, { recursive: true }); fs.mkdirSync(files, { recursive: true });
  let writing = Promise.resolve(), failed = false, busy = performance.eventLoopUtilization(), cpu = process.cpuUsage();
  const write = (file, make) => { writing = writing.then(async () => { if (failed) return; const part = `${file}.part`; await fs.promises.writeFile(part, await make()); await fs.promises.rename(part, file); }).catch((e) => { if (!failed) say(`debug run: ${e.message}: nothing more is recorded`); failed = true; run.stop(); }); };
  const run = recorder({
    now, ...(every ? { every } : {}), ...(most ? { most } : {}),
    keep: (kind, name, text) => write(path.join(kind === 'samples' ? samples : files, name), () => (kind === 'samples' ? gzip(text) : text)),
    // (how long Node's thread was busy and the processor time of the whole process, since the sample before)
    host() { const loop = performance.eventLoopUtilization(), used = process.cpuUsage(cpu), page = loop.active - busy.active; busy = loop; cpu = process.cpuUsage(); return { page: tenths(page), cpu: tenths((used.user + used.system) / 1000), memory: { process: process.memoryUsage.rss() } }; },
  });
  run.json('start.json', maskedIn({
    format: 'pisco-debug-run', version: 1, began: new Date().toISOString(), tags, ...about, settings: settingsOf(env),
    computer: computer(),
  }, ['args', 'settings']));
  // (a pipeline's name is its shaders', which are the app's to name: masked as what the app printed is)
  const drawn = (by) => run.drawn(by.named ? { ...by, named: { get: (k) => { const name = by.named.get(k); return name === undefined ? undefined : masked(name); } } } : by);
  return { long: run.long, drawn, frame: run.frame, async end() { run.end(); await writing; } };
}
