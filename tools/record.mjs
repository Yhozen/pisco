// SPDX-License-Identifier: GPL-2.0-or-later
// Films an app that tools/run-chrome.mjs has open (STEER=1), as it is shown and heard, at its own speed:
//   node tools/record.mjs <port> <out.mp4> <seconds> ['<command> ; <command> ...']
// The commands are tools/steer.mjs's, which it starts beside the film, so an app is filmed while it is played. For the sound,
// the page has to be opened with this program's tap, before its own scripts:
//   INIT_SCRIPT="$(node tools/record.mjs --tap)" STEER=1 URL=<`pisco open --no-browser`'s address> node tools/run-chrome.mjs
// (CAPTURE=<out.mp4> of run-chrome.mjs records every frame on a virtual clock, and needs its own server: this works on any
// page, and drops what the browser drops. No `reload` or `goto` among the commands: the film is the page's. The first sound of a
// page is taken, when it has several.) Chrome's own recorder makes the film (canvas.captureStream, MediaRecorder);
// ffmpeg makes it an mp4, a picture of its middle (<out>.jpg) and a sheet of 12 frames to look at (<out>-sheet.jpg).
import fs from 'node:fs'; import { spawn, spawnSync } from 'node:child_process'; import path from 'node:path'; import { fileURLToPath } from 'node:url';
// what goes to the speakers goes to a stream too
const TAP = `(() => { const connect = AudioNode.prototype.connect; AudioNode.prototype.connect = function (to, ...rest) { if (to instanceof AudioDestinationNode && this.context.createMediaStreamDestination) { const c = this.context; c.swTap ??= c.createMediaStreamDestination(); (window.swTaps ??= new Set()).add(c.swTap); connect.call(this, c.swTap); } return connect.call(this, to, ...rest); }; })()`;
const [port, out, seconds, commands] = process.argv.slice(2);
if (port === '--tap') { console.log(TAP); process.exit(0); }
if (!+port || !out || !(+seconds > 0)) { console.error("usage: node tools/record.mjs <DevTools port> <out.mp4> <seconds> ['<steer.mjs commands>']"); process.exit(2); }
if (/(^|\s;\s)\s*(reload|goto)\b/.test(commands || '')) { console.error('record: a page loaded again takes its film with it: no reload or goto'); process.exit(2); }
let page; try { page = (await (await fetch(`http://127.0.0.1:${port}/json/list`)).json()).find((t) => t.type === 'page'); } catch (e) { console.error(`record: no Chrome answers on DevTools port ${port} (${e.cause?.code || e.message})`); process.exit(1); }
if (!page) { console.error(`record: Chrome on port ${port} has no page`); process.exit(1); }
const ws = new WebSocket(page.webSocketDebuggerUrl); await new Promise((ok, no) => { ws.addEventListener('open', ok); ws.addEventListener('error', () => no(new Error('the page did not take the connection'))); });
let id = 0; const waiting = new Map();
ws.addEventListener('message', (m) => { const d = JSON.parse(m.data); waiting.get(d.id)?.(d); waiting.delete(d.id); });
const js = (expression) => new Promise((r) => { waiting.set(++id, r); ws.send(JSON.stringify({ id, method: 'Runtime.evaluate', params: { expression, awaitPromise: true, returnByValue: true } })); })
  .then((d) => { if (d.result?.exceptionDetails || d.error) throw new Error(d.error?.message || d.result.exceptionDetails.exception?.description); return d.result.result.value; });
const about = await js(`(() => { const canvas = document.querySelector('canvas'); if (!canvas) throw new Error('the page has no canvas');
  const s = canvas.captureStream(60), taps = [...(window.swTaps || [])]; if (taps.length) s.addTrack(taps[0].stream.getAudioTracks()[0]);
  const type = ['video/webm;codecs=vp9,opus', 'video/webm;codecs=vp8,opus'].find((t) => MediaRecorder.isTypeSupported(t));
  const r = window.swFilm = { parts: [], rec: new MediaRecorder(s, { mimeType: type, videoBitsPerSecond: 20e6, audioBitsPerSecond: 192e3 }), from: window.swGpu?.presents ?? 0, at: performance.now() };
  r.rec.ondataavailable = (e) => r.parts.push(e.data); r.rec.start(1000); return JSON.stringify({ width: canvas.width, height: canvas.height, sound: !!taps.length }); })()`);
console.log(`record: ${about}, ${seconds} s`);
let failed = 0;
const steer = commands ? spawn(process.execPath, [path.join(path.dirname(fileURLToPath(import.meta.url)), 'steer.mjs'), port, commands], { stdio: ['ignore', 'inherit', 'inherit'] }) : null;
steer?.on('exit', (code) => { failed = code || 0; });
await new Promise((r) => setTimeout(r, seconds * 1000));
if (steer && steer.exitCode === null) { console.error('record: the commands took longer than the film, and were stopped: a key may still be down'); steer.kill(); }
const end = JSON.parse(await js(`(async () => { const f = window.swFilm; await new Promise((r) => { f.rec.onstop = r; f.rec.stop(); }); f.all = new Uint8Array(await new Blob(f.parts).arrayBuffer());
  return JSON.stringify({ bytes: f.all.length, presents: (window.swGpu?.presents ?? 0) - f.from, ms: performance.now() - f.at, errors: window.swGpu?.errors?.count ?? null, skipped: window.swGpu?.skipped ?? null }); })()`));
const raw = `${out}.webm`; fs.mkdirSync(path.dirname(path.resolve(out)), { recursive: true }); const fd = fs.openSync(raw, 'w');
for (let at = 0; at < end.bytes; at += 3 << 20) fs.writeSync(fd, Buffer.from(await js(`(() => { const b = window.swFilm.all.subarray(${at}, ${at + (3 << 20)}); let s = ''; for (let i = 0; i < b.length; i += 32768) s += String.fromCharCode(...b.subarray(i, i + 32768)); return btoa(s); })()`), 'base64'));
fs.closeSync(fd); await js('delete window.swFilm'); ws.close();
const ff = (...a) => { const r = spawnSync('ffmpeg', ['-v', 'error', '-y', ...a], { stdio: ['ignore', 'inherit', 'inherit'] }); if (r.status) { console.error(`record: ffmpeg failed; the film as Chrome made it: ${raw}`); process.exit(1); } };
const stem = out.replace(/\.mp4$/, '');
ff('-i', raw, '-vf', 'fps=60,scale=trunc(iw/2)*2:trunc(ih/2)*2', '-c:v', 'libx264', '-preset', 'veryfast', '-crf', '18', '-pix_fmt', 'yuv420p', '-c:a', 'aac', '-b:a', '192k', '-movflags', '+faststart', out);
ff('-ss', String(seconds / 2), '-i', out, '-frames:v', '1', '-q:v', '3', `${stem}.jpg`);
ff('-i', out, '-vf', `fps=12/${seconds},scale=480:-2,tile=4x3`, '-frames:v', '1', '-q:v', '4', `${stem}-sheet.jpg`);
fs.unlinkSync(raw);
console.log(`record: ${out}, ${(fs.statSync(out).size / 1e6).toFixed(1)} MB; the app presented ${(end.presents / end.ms * 1000).toFixed(1)} frames a second${end.errors === null ? '' : `, ${end.errors} WebGPU errors, left out: ${JSON.stringify(end.skipped)}`}`);
if (failed) { console.error('record: the commands ended with an error (above)'); process.exit(1); }
