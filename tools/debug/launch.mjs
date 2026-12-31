// SPDX-License-Identifier: GPL-2.0-or-later
// The debug launcher (docs/debug-runs.md): starts an app as a debug run, and is still there when the app is not. It keeps what the
// app printed, each line with its time; the moments a line marks; how the run ended; whether the computer was on its battery; and
// sends the run's files as they come (send.mjs). The app is a process of its own: a driver that takes it down leaves this one to
// send the last of it, and a key never enters the app's process.
import { execFileSync, spawn } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import zlib from 'node:zlib'; import { StringDecoder } from 'node:string_decoder'; import { fileURLToPath } from 'node:url';
import { computer, masked, maskedIn, settingsOf, tagsOf } from '../../web/gpu/debug-run.mjs'; import { FIRST, KINDS, LAST, MOST } from '../../web/debug/names.js';
import { machine, power } from './machine.mjs'; import { meantFor, sendRun } from './send.mjs';

const HEAD = 4 << 20, TAIL = 12 << 20;   // of a log longer than both, the lines between are left out: its start and its end say most
const LINE = 1 << 16, MARKS = 4096;       // a line longer than this is cut into lines; of more moments than these, only their count is kept
const runNode = fileURLToPath(new URL('../../web/run-node.mjs', import.meta.url));

// What a program printed: [when (the clock's ms), 1 or 2 (its output or its errors), the line]
export class Log {
  constructor(now = () => Date.now()) { Object.assign(this, { now, head: [], tail: [], headBytes: 0, tailBytes: 0, lines: 0, left: 0, part: { 1: '', 2: '' }, decoders: { 1: new StringDecoder('utf8'), 2: new StringDecoder('utf8') }, heard: () => {} }); }
  write(fd, bytes) {
    const lines = (this.part[fd] + this.decoders[fd].write(bytes)).split('\n'); this.part[fd] = lines.pop(); for (const l of lines) this.line(fd, l.replace(/\r$/, ''));
    while (this.part[fd].length > LINE) { this.line(fd, this.part[fd].slice(0, LINE)); this.part[fd] = this.part[fd].slice(LINE); }   // (a program that never ends its line)
  }
  end() { for (const fd of [1, 2]) { const rest = this.part[fd] + this.decoders[fd].end(); this.part[fd] = ''; if (rest) this.line(fd, rest); } }
  line(fd, text) {
    const one = [this.now(), fd, text], size = text.length + 16; this.lines++; this.heard(one);
    if (!this.tail.length && !this.left && this.headBytes + size <= HEAD) { this.head.push(one); this.headBytes += size; return; }   // (the start is whole lines in a row: once one went to the end, all do)
    this.tail.push(one); this.tailBytes += size;
    while (this.tailBytes > TAIL) { this.tailBytes -= this.tail.shift()[2].length + 16; this.left++; }
  }
  last(n) { return [...this.head, ...this.tail].slice(-n).map((l) => l[2]); }
  // the text: `<ms since the run began>\t<1 or 2>\t<the line>`
  text(began) { const say = ([t, fd, text]) => `${Math.round(t - began)}\t${fd}\t${masked(text)}`; return [...this.head.map(say), ...(this.left ? [`\t\t(${this.left} lines left out)`] : []), ...this.tail.map(say)].join('\n') + '\n'; }
}
// `<name>=<path>`: after the app ended, the file at the path is kept in the run as files/<name>; of a folder, its newest file
export function added(spec) {
  const m = /^([^=]+)=(.+)$/.exec(spec); if (!m || !KINDS.files.test(m[1]) || m[1].endsWith('.part') || [FIRST, LAST, 'gpu.json', 'machine.json', 'log.txt.gz'].includes(m[1])) throw new Error(`--add ${spec}: <name>=<path>, the name of small letters, digits and "-" with an ending, and none of the run's own`);
  return { name: m[1], from: m[2] };
}
// The file an --add names: the path itself, or of a folder its newest file that this run wrote (not older than the run; a link in
// the folder is not followed: what it names is another's). No larger than a place takes
function newest(from, since) {
  let file = from;
  if (fs.statSync(from).isDirectory()) {
    const own = fs.readdirSync(from).map((n) => path.join(from, n)).map((f) => [f, fs.lstatSync(f)]).filter(([, st]) => st.isFile() && st.mtimeMs >= since - 2000).sort((a, b) => b[1].mtimeMs - a[1].mtimeMs);
    if (!own.length) throw new Error('no file of this run in it'); [[file]] = own;
  }
  const st = fs.statSync(file); if (!st.isFile()) throw new Error('not a file'); if (st.size > MOST.files) throw new Error(`${st.size} bytes, more than a place takes (${MOST.files})`);
  return file;
}
// Ends every program that `pid` started and that still says so (one whose own parent has ended is nobody's, and is not found)
function endAll(pid) {
  if (process.platform === 'win32') { try { execFileSync(path.join(process.env.SystemRoot || 'C:\\Windows', 'System32', 'taskkill.exe'), ['/T', '/F', '/PID', String(pid)], { stdio: 'ignore' }); } catch {} return; }
  let rows = []; try { rows = execFileSync('/bin/ps', ['-A', '-o', 'pid=,ppid='], { encoding: 'utf8' }).trim().split('\n').map((l) => l.trim().split(/\s+/).map(Number)); } catch {}
  const below = (p) => rows.filter(([, parent]) => parent === p).flatMap(([c]) => [...below(c), c]);
  for (const p of below(pid)) { try { process.kill(p, 'SIGKILL'); } catch {} }
}
// `<name>=<pattern>`: each line the app prints that the pattern finds is a moment of that name
export function marked(spec) { const m = /^([a-z][a-z0-9-]{0,31})=(.+)$/.exec(spec); if (!m) throw new Error(`--mark ${spec}: <name>=<pattern>`); return { name: m[1], pattern: new RegExp(m[2]) }; }

// Starts `command` and stays until it has ended and its run is sent, or `patience` ms after its end (`reach` ms for a place that
// gives no answer). `outside`: the command is a program of this computer, not an app of pisco's (the real game, to compare with):
// its log, its end and the files added are its run. `written(folder)`: told once the run has its end, before it is all sent.
// `terminal`: a person at a terminal started it. `most`: after that many seconds the program is ended, with what it started (a step
// of a kit must not wait for ever); `cwd`: the folder an outside program runs in; `part`: { fromMark, toMark, last }, the part of
// the run its figures are read of (a benchmark's flight, without the loading before it), kept with its end for whoever reads it;
// `skip`: the names of places the run is for, but which are not asked now (they gave no answer a moment ago).
// Answers { code, signal, late, interrupted, folder, sent, lingering }; `interrupted`: the signal this program was sent meanwhile;
// `lingering`: a promise, when a program the app left behind still has the app's output open, for the moment it closes
// (`host`, `facts`, `powered`: the host that runs an app, and what says the machine and its power: others in the test)
export async function launch({ command, folder, outside = false, tags = '', note = null, marks = [], add = [], places = [], skip = [], patience = 120_000, reach = 10_000, most = 0, cwd = undefined, part = null, written = () => {}, terminal = [process.stdin, process.stdout, process.stderr].some((s) => s.isTTY), env = process.env, say = (s) => process.stderr.write(`${s}\n`), out = process.stdout, err = process.stderr, now = () => Date.now(), host = runNode, facts = machine, powered = power }) {
  // (`free`: the fields that hold what the computer or the app wrote, which are masked; the rest are the run's own words)
  const files = path.join(folder, 'files'), write = (name, what) => { fs.writeFileSync(path.join(files, `${name}.part`), what); fs.renameSync(path.join(files, `${name}.part`), path.join(files, name)); }, json = (name, what, free = []) => write(name, JSON.stringify(maskedIn(what, free), null, 1));
  const ownStart = (t) => json(FIRST, { format: 'pisco-debug-run', version: 1, began: new Date(t).toISOString(), tags: tagsOf(tags), app: { name: path.basename(command[0], path.extname(command[0])) }, args: command.slice(1), launcher: true, ...(outside ? { outside: true } : {}), settings: outside ? {} : settingsOf(env), computer: computer() }, ['args', 'settings']);
  if (new Set(add.map((a) => a.name)).size !== add.length) throw new Error('--add: two files of one name');
  for (const k of ['fromMark', 'toMark']) if (part?.[k] != null && !marks.some((m) => m.name === part[k])) throw new Error(`the part is ${k === 'fromMark' ? 'from' : 'to'} "${part[k]}", and no --mark has that name`);
  tagsOf(tags); fs.mkdirSync(files, { recursive: true }); const t0 = now(); if (outside) ownStart(t0);
  meantFor(folder, places);   // (the places this run is for: what could not be sent goes to them later, and to no other)
  const known = facts().then((m) => json('machine.json', m)).catch(() => {});
  out.on?.('error', () => {}); err.on?.('error', () => {});   // (whoever reads what the app prints may go away: the run goes on)
  let ended = false; const sending = places.length ? sendRun({ folder, places: places.filter((p) => !skip.includes(p.name)), over: () => ended, patience, reach, say }) : Promise.resolve([]); sending.catch(() => {});

  const log = new Log(now), moments = []; let unmarked = 0; log.heard = ([t, , text]) => { for (const m of marks) if (m.pattern.test(text)) { if (moments.length < MARKS) moments.push({ name: m.name, t }); else unmarked++; } };
  const child = outside ? spawn(command[0], command.slice(1), { stdio: ['inherit', 'pipe', 'pipe'], env, cwd }) : spawn(process.execPath, [host, ...command], { stdio: ['inherit', 'pipe', 'pipe'], env: { ...env, SW_GPU: env.SW_GPU ?? 'native', SW_DEBUG_RUN: folder, SW_DEBUG_TAGS: tags } });
  let logging = true; child.stdout.on('data', (b) => { out.write(b); if (logging) log.write(1, b); }); child.stderr.on('data', (b) => { err.write(b); if (logging) log.write(2, b); });
  // A signal is the app's: it ends as it does, and this one stays for the end of the run. At a terminal a Ctrl-C, and the
  // terminal's closing, reach the app on their own, and are not given to it a second time (an app takes a second one for "now,
  // without saving"). Elsewhere a signal was sent to this program alone, and is passed on. SIGTERM is always one program's
  const running = () => child.exitCode === null && child.signalCode === null, pass = (s) => { try { if (running()) child.kill(s); } catch {} };
  let interrupted = null; const got = (s, on) => () => { interrupted ??= s; if (on) pass(s); };
  const on = { SIGTERM: got('SIGTERM', true), SIGINT: got('SIGINT', !terminal), SIGHUP: got('SIGHUP', !terminal) };
  for (const [s, f] of Object.entries(on)) process.on(s, f);
  // (one that takes longer than it may is ended at once, with what it started: it is asked nothing, since one that hangs would not answer)
  let late = false; const limit = most ? setTimeout(() => { if (!running()) return; late = true; say(`debug: it is ended after ${most} s`); endAll(child.pid); pass('SIGKILL'); }, most * 1000) : null;
  // The app's end is its own (`exit`). A program it left behind may hold its output open for as long as it likes: what that one
  // prints in the two seconds after is still the run's, and then the run is written and sent without it. Its output is read on
  // (`lingering`), so that it is not ended for printing to nobody
  let exited = null, shut = false; const closing = new Promise((go) => { child.on('close', () => { shut = true; go(); }); });
  const { code, signal, failed } = await new Promise((go) => {
    child.on('error', (e) => go({ code: 127, signal: null, failed: e.message })); child.on('close', (c, s) => go({ code: c, signal: s }));
    child.on('exit', (c, s) => { exited = now(); setTimeout(() => go({ code: c, signal: s }), 2000).unref(); });
  });
  const closed = exited ?? now(); clearTimeout(limit); log.end(); logging = false; if (failed) say(`debug: ${command[0]} did not start: ${failed}`);

  // the run's clock is its recorder's; a run nothing recorded (an outside program, an app that ended before its host began) has this one's
  let began = t0; try { began = Date.parse(JSON.parse(fs.readFileSync(path.join(files, FIRST), 'utf8')).began) || t0; } catch { ownStart(t0); }
  await known; const kept = [];
  if (log.lines) write('log.txt.gz', zlib.gzipSync(log.text(began)));
  for (const { name, from } of add) { try { fs.copyFileSync(newest(from, t0), path.join(files, `${name}.part`)); fs.renameSync(path.join(files, `${name}.part`), path.join(files, name)); kept.push(name); } catch (e) { say(`debug: ${name} is not added: ${from}: ${e.message}`); } }
  json(LAST, {
    ended: new Date(closed).toISOString(), code, signal, ...(failed ? { failed } : {}), ...(late ? { late: most } : {}), ...(part && Object.values(part).some((v) => v != null) ? { part: Object.fromEntries(Object.entries(part).filter(([, v]) => v != null)) } : {}), seconds: Math.round((closed - began) / 100) / 10, ...(note ? { note } : {}),
    marks: moments.map(({ name, t }) => ({ name, at: Math.round(t - began) })), ...(unmarked ? { marks_left_out: unmarked } : {}), log: { lines: log.lines, left_out: log.left }, added: kept, power: await powered().catch(() => null),
    ...(code !== 0 ? { last: log.last(20).map((l) => (l.length > 2000 ? `${l.slice(0, 2000)} (${l.length - 2000} more)` : l)) } : {}),
  }, ['failed', 'note', 'last']);
  try { written(folder); } catch (e) { say(`debug: ${e.message}`); }
  for (const [s, f] of Object.entries(on)) process.off(s, f);   // (the run has its end: a Ctrl-C now ends the sending, and `send` sends the rest)
  ended = true; const sent = await sending.catch((e) => { say(`debug: the run is not sent: ${e.message}`); return []; });
  for (const s of sent) say(`debug: ${s.place}: ${s.kept} files kept${s.refused ? `, ${s.refused} refused` : ''}${s.left ? `, ${s.left} not sent${s.why ? ` (${s.why})` : ''}: node tools/debug.mjs send sends them` : ''}`);
  return { code, signal, late, interrupted, folder, sent, lingering: shut || failed ? null : closing };
}
