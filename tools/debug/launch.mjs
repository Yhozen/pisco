// SPDX-License-Identifier: GPL-2.0-or-later
// The debug launcher (docs/debug-runs.md): starts an app as a debug run, and is still there when the app is not. It keeps what the
// app printed, each line with its time; the moments a line marks; how the run ended; whether the computer was on its battery; and
// sends the run's files as they come (send.mjs). The app is a process of its own: a driver that takes it down leaves this one to
// send the last of it, and a key never enters the app's process.
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { StringDecoder } from 'node:string_decoder'; import { fileURLToPath } from 'node:url';
import { computer, masked, maskedAll, tagsOf } from '../../web/gpu/debug-run.mjs'; import { FIRST, KINDS, LAST } from '../../web/debug/names.js';
import { machine, power } from './machine.mjs'; import { sendRun } from './send.mjs';

const HEAD = 4 << 20, TAIL = 12 << 20;   // of a log longer than both, the lines between are left out: its start and its end say most
const runNode = fileURLToPath(new URL('../../web/run-node.mjs', import.meta.url));

// What a program printed: [when (the clock's ms), 1 or 2 (its output or its errors), the line]
export class Log {
  constructor(now = () => Date.now()) { Object.assign(this, { now, head: [], tail: [], headBytes: 0, tailBytes: 0, lines: 0, left: 0, part: { 1: '', 2: '' }, decoders: { 1: new StringDecoder('utf8'), 2: new StringDecoder('utf8') }, heard: () => {} }); }
  write(fd, bytes) { const lines = (this.part[fd] + this.decoders[fd].write(bytes)).split('\n'); this.part[fd] = lines.pop(); for (const l of lines) this.line(fd, l.replace(/\r$/, '')); }
  end() { for (const fd of [1, 2]) { const rest = this.part[fd] + this.decoders[fd].end(); this.part[fd] = ''; if (rest) this.line(fd, rest); } }
  line(fd, text) {
    const one = [this.now(), fd, text], size = text.length + 16; this.lines++; this.heard(one);
    if (this.headBytes + size <= HEAD) { this.head.push(one); this.headBytes += size; return; }
    this.tail.push(one); this.tailBytes += size;
    while (this.tailBytes > TAIL) { this.tailBytes -= this.tail.shift()[2].length + 16; this.left++; }
  }
  last(n) { return [...this.head, ...this.tail].slice(-n).map((l) => l[2]); }
  // the text: `<ms since the run began>\t<1 or 2>\t<the line>`
  text(began) { const say = ([t, fd, text]) => `${Math.round(t - began)}\t${fd}\t${masked(text)}`; return [...this.head.map(say), ...(this.left ? [`\t\t(${this.left} lines left out)`] : []), ...this.tail.map(say)].join('\n') + '\n'; }
}
// `<name>=<path>`: after the app ended, the file at the path is kept in the run as files/<name>; of a folder, its newest file
export function added(spec) {
  const m = /^([^=]+)=(.+)$/.exec(spec); if (!m || !KINDS.files.test(m[1]) || [FIRST, LAST, 'gpu.json', 'machine.json', 'log.txt.gz'].includes(m[1])) throw new Error(`--add ${spec}: <name>=<path>, the name of small letters, digits and "-" with an ending, and none of the run's own`);
  return { name: m[1], from: m[2] };
}
const newest = (from) => { if (!fs.statSync(from).isDirectory()) return from; const files = fs.readdirSync(from).map((n) => path.join(from, n)).filter((f) => fs.statSync(f).isFile()); if (!files.length) throw new Error('no file in it'); return files.sort((a, b) => fs.statSync(b).mtimeMs - fs.statSync(a).mtimeMs)[0]; };
// `<name>=<pattern>`: each line the app prints that the pattern finds is a moment of that name
export function marked(spec) { const m = /^([a-z][a-z0-9-]{0,31})=(.+)$/.exec(spec); if (!m) throw new Error(`--mark ${spec}: <name>=<pattern>`); return { name: m[1], pattern: new RegExp(m[2]) }; }

// Starts `command` and stays until it has ended and its run is sent, or `patience` ms after its end. `outside`: the command is a
// program of this computer, not an app of pisco's (the real game, to compare with): its log, its end and the files added are its run.
// Answers { code, signal, folder, sent }
export async function launch({ command, folder, outside = false, tags = '', note = null, marks = [], add = [], places = [], patience = 120_000, env = process.env, say = (s) => process.stderr.write(`${s}\n`), out = process.stdout, err = process.stderr, now = () => Date.now() }) {
  const files = path.join(folder, 'files'), write = (name, what) => { fs.writeFileSync(path.join(files, `${name}.part`), what); fs.renameSync(path.join(files, `${name}.part`), path.join(files, name)); }, json = (name, what) => write(name, JSON.stringify(maskedAll(what), null, 1));
  const ownStart = (t) => json(FIRST, { format: 'pisco-debug-run', version: 1, began: new Date(t).toISOString(), tags: tagsOf(tags), app: { name: path.basename(command[0], path.extname(command[0])) }, args: command.slice(1), launcher: true, ...(outside ? { outside: true } : {}), settings: {}, computer: computer() });
  tagsOf(tags); fs.mkdirSync(files, { recursive: true }); const t0 = now(); if (outside) ownStart(t0);
  const facts = machine().then((m) => json('machine.json', m)).catch(() => {});
  let ended = false; const sending = places.length ? sendRun({ folder, places, over: () => ended, patience, say }) : Promise.resolve([]); sending.catch(() => {});

  const log = new Log(now), moments = []; log.heard = ([t, , text]) => { for (const m of marks) if (m.pattern.test(text)) moments.push({ name: m.name, t }); };
  const child = outside ? spawn(command[0], command.slice(1), { stdio: ['inherit', 'pipe', 'pipe'], env }) : spawn(process.execPath, [runNode, ...command], { stdio: ['inherit', 'pipe', 'pipe'], env: { ...env, SW_GPU: env.SW_GPU ?? 'native', SW_DEBUG_RUN: folder, SW_DEBUG_TAGS: tags } });
  child.stdout.on('data', (b) => { out.write(b); log.write(1, b); }); child.stderr.on('data', (b) => { err.write(b); log.write(2, b); });
  // (a Ctrl-C reaches the app too, which ends as it does: this one stays for the end of the run)
  const quiet = () => {}, pass = () => child.kill('SIGTERM'); process.on('SIGINT', quiet); process.on('SIGTERM', pass);
  const { code, signal, failed } = await new Promise((go) => { child.on('error', (e) => go({ code: 127, signal: null, failed: e.message })); child.on('close', (c, s) => go({ code: c, signal: s })); });
  process.off('SIGINT', quiet); process.off('SIGTERM', pass); log.end(); if (failed) say(`debug: ${command[0]} did not start: ${failed}`);

  // the run's clock is its recorder's; a run nothing recorded (an outside program, an app that ended before its host began) has this one's
  let began = t0; try { began = Date.parse(JSON.parse(fs.readFileSync(path.join(files, FIRST), 'utf8')).began) || t0; } catch { ownStart(t0); }
  await facts; const kept = [];
  if (log.lines) write('log.txt.gz', zlib.gzipSync(log.text(began)));
  for (const { name, from } of add) { try { fs.copyFileSync(newest(from), path.join(files, `${name}.part`)); fs.renameSync(path.join(files, `${name}.part`), path.join(files, name)); kept.push(name); } catch (e) { say(`debug: ${name} is not added: ${from}: ${e.message}`); } }
  json(LAST, {
    ended: new Date(now()).toISOString(), code, signal, ...(failed ? { failed } : {}), seconds: Math.round((now() - began) / 100) / 10, ...(note ? { note } : {}),
    marks: moments.map(({ name, t }) => ({ name, at: Math.round(t - began) })), log: { lines: log.lines, left_out: log.left }, added: kept, power: await power().catch(() => null),
    ...(code !== 0 ? { last: log.last(20) } : {}),
  });
  ended = true; const sent = await sending.catch((e) => { say(`debug: the run is not sent: ${e.message}`); return []; });
  for (const s of sent) say(`debug: ${s.place}: ${s.kept} files kept${s.refused ? `, ${s.refused} refused` : ''}${s.left ? `, ${s.left} not sent${s.why ? ` (${s.why})` : ''}: node tools/debug.mjs send sends them` : ''}`);
  return { code, signal, folder, sent };
}
