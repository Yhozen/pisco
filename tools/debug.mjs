// SPDX-License-Identifier: GPL-2.0-or-later
// The debug launcher, for development (docs/debug-runs.md). PISCO Play and `pisco` never start it, and send nothing.
//   node tools/debug.mjs run [options] <image> [the app's arguments]       an app on the native host, as a debug run
//   node tools/debug.mjs run [options] <app.wasm> <exe> [arguments]        the same, without an image
//   node tools/debug.mjs run --outside [options] <program> [arguments]     a program of this computer (the real game, to compare with)
//   node tools/debug.mjs send [options] [<run's folder>...]                runs made by hand, or not sent yet (without a folder: all of --runs)
//   node tools/debug.mjs collect [--port <n>] [--runs <folder>] [options]  this computer takes runs, and passes them on to its places
//                               (--host <name:port>: one more name it is asked by, beside this computer's and a tailnet's)
//   node tools/debug.mjs steps [options] <steps.json> [a step's name...]   the steps of a test, a debug run each (tools/debug/steps.mjs)
//   node tools/debug.mjs kit [--for <system>-<arch>] [--to <url>] <steps.json>   that test as an archive for another computer (tools/debug/kit.mjs)
// Options:
//   --to <url> [--key <file>]   a place that takes runs, and the file with its key if it asks for one; more than once
//   --places <file>             the places as a file, { "to": [{ "url", "key" }] } (default: debug.json in PISCO's home folder)
//   --runs <folder>             where runs are kept (default: debug-runs in PISCO's home folder; for collect, out/debug-collected)
//   --tag <name>=<value>        tells this run from another (SW_DEBUG_TAGS); more than once
//   --note <text>               kept with the run's end
//   --mark <name>=<pattern>     each line the app prints that the pattern finds is a moment of that name (tools/debug-run.mjs --from-mark)
//   --add <name>=<path>         after the app ended, that file (of a folder, its newest) is kept in the run as files/<name>
//   --most <seconds>            the app is ended when it takes longer
//   --level run | gpu           how much is recorded. run (the default): each frame's time, the counters, the log, the end.
//                               gpu: how busy the GPU and the host's threads were too (SW_GPU_LOAD=1; with SW_GPU_LOAD=2 in the
//                               environment, by pipeline). Not of a program --outside
//   --from-mark <name>, --to-mark <name>, --last <seconds>   the part of the run its figures are read of, kept with it: between
//                               two of its marks, or the seconds before one (tools/debug-run.mjs reads that part unless told another)
// collect:  --kits <folder>     the kits it hands out at /kits/<archive> (default: out/debug-kits)
// kit:      --for <system>-<arch>   the computer it is for (default: this one's; win32-x64, darwin-arm64, linux-x64, ...)
//           --out <folder>      where it is made (default: out/debug-kits)
//           --node none | <program>   without a Node of its own (that computer's runs it), or with that one
//           --addon <file>      the native host's add-on for that computer (default: target/native-gpu's)
// Each takes its own options and says so of another's.
// The app's own settings are the environment's, as for web/run-node.mjs (SW_WINDOW=full, SW_ENVIRON, ...). Without a place the run
// is kept and nothing is sent.
// It ends as its work did. run: with the app's own code (1 when a signal ended it, 127 when it did not start); a run that could
// not be sent does not change that. A signal is the app's: at a terminal a Ctrl-C reaches the app on its own, elsewhere it is passed
// on; the launcher stays for the run's end. It also stays while a program the app left behind has the app's output open.
// send: 0 when nothing is left to send, 1 when a file was refused or is left. steps: 0 when every step was as it should be, 1 when
// one was not, or a signal stopped them. kit: 0 when it is made, 1 when it could not be (a download, the disk, an add-on that is
// not built). 2, for each: what was asked for cannot be done as it was written.
import fs from 'node:fs'; import os from 'node:os'; import path from 'node:path';
import { FIRST, LAST, runName } from '../web/debug/names.js'; import { tagsOf } from '../web/gpu/debug-run.mjs'; import { plain, said } from './debug-run.mjs';
import { beside, collector } from './debug/collect.mjs'; import { added, launch, marked } from './debug/launch.mjs'; import { answered, away, meantOf, placeAt, placesOf, runsIn, sendRun } from './debug/send.mjs';
import { LEVELS, levelEnv, planOf, runSteps } from './debug/steps.mjs';

for (const o of [process.stdout, process.stderr]) o.on('error', () => {});   // (whoever reads this may go away: the work goes on)
// (what is said may quote a run, a file or an answer of somebody else's: each line goes to the terminal as plain text)
const say = (s) => process.stderr.write(`${String(s).split('\n').map(plain).join('\n')}\n`), stop = (line, code = 2) => { say(line); process.exit(code); };
const home = process.env.PISCO_HOME || path.join(os.homedir(), '.pisco'), mine = (p) => p.replace(/^~(?=$|[\\/])/, os.homedir());
const [verb, ...argv] = process.argv.slice(2), o = { to: [], tag: [], mark: [], add: [], host: [], rest: [] };
const takes = { '--to': 1, '--key': 1, '--places': 1, '--runs': 1, '--tag': 1, '--note': 1, '--mark': 1, '--add': 1, '--most': 1, '--from-mark': 1, '--to-mark': 1, '--last': 1, '--level': 1, '--port': 1, '--host': 1, '--kits': 1, '--for': 1, '--out': 1, '--node': 1, '--addon': 1, '--outside': 0 };
// (what each takes: an option of another is said, not passed over)
const FOR = { run: ['to', 'key', 'places', 'runs', 'tag', 'note', 'mark', 'add', 'most', 'from-mark', 'to-mark', 'last', 'level', 'outside'], send: ['to', 'key', 'places', 'runs'], collect: ['to', 'key', 'places', 'runs', 'port', 'host', 'kits'], steps: ['to', 'key', 'places', 'runs'], kit: ['to', 'for', 'out', 'node', 'addon'] };
const usage = 'node tools/debug.mjs run [options] <image> [arguments] | run --outside [options] <program> [arguments] | send [options] [<folder>...] | collect [--port <n>] [options]\n  | steps [options] <steps.json> [a step\'s name...] | kit [--for <system>-<arch>] [--to <url>] <steps.json>\n(the options: the head of tools/debug.mjs)';
if (!['run', 'send', 'collect', 'steps', 'kit'].includes(verb)) stop(usage);
// (options come before the app: what follows it is the app's)
while (argv.length) {
  const a = argv.shift(); if (!Object.hasOwn(takes, a)) { if (a.startsWith('--')) stop(`debug: no option ${a} (the options: the head of tools/debug.mjs)`); o.rest = [a, ...argv]; break; }
  const v = takes[a] ? argv.shift() ?? stop(`${a} needs a value`) : true, k = a.slice(2);
  if (verb === 'kit' && ['key', 'places'].includes(k)) stop('debug: a kit carries no key: --to <url> alone, the address of a collector');
  if (!FOR[verb].includes(k)) stop(`debug: ${verb} has no option ${a} (it has ${FOR[verb].map((x) => `--${x}`).join(', ')})`);
  if (k === 'to') o.to.push({ url: v, key: null }); else if (k === 'key') (o.to.at(-1) ?? stop('--key comes after its --to')).key = mine(v); else if (Array.isArray(o[k])) o[k].push(v); else o[k] = v;
}
let places = [];
// (a kit is made with the addresses alone: it carries no key, and the places of this computer's own file are not its)
if (verb !== 'kit') try {
  const file = o.places ?? path.join(home, 'debug.json');
  places = o.to.length ? o.to.map(({ url, key }) => placeAt(url, key)) : o.places || fs.existsSync(file) ? placesOf(file) : [];
} catch (e) { stop(`debug: ${e.message}`); }
const seconds = (v, what = '--most') => (v === undefined ? 0 : Number(v) > 0 ? Number(v) : stop(`${what} is seconds`));
const part = () => (o['from-mark'] || o['to-mark'] || o.last ? { fromMark: o['from-mark'] ?? null, toMark: o['to-mark'] ?? null, last: o.last === undefined ? null : seconds(o.last, '--last') } : null);
const sentLine = (s) => `debug: ${s.place}: ${s.kept} files kept${s.refused ? `, ${s.refused} refused` : ''}${s.left ? `, ${s.left} not sent${s.why ? ` (${s.why})` : ''}` : ''}`;
// Each run to its places, a run after the other. A place that gave no answer, or does not know the key, is not asked for the
// runs after it: `each(folder, tally)` is told of every run and place that was asked
async function sendAll(folders, placesOf1, options, each) {
  const dead = new Set();
  for (const folder of folders) {
    const to = placesOf1(folder).filter((p) => !dead.has(p.name)); if (!to.length) continue;
    try { for (const s of await sendRun({ folder, places: to, say, ...options })) { if (s.left && !answered(s.why)) dead.add(s.place); each(folder, s); } } catch (e) { each(folder, null, e); }
  }
}

if (verb === 'run' && o.rest.length) {
  const runs = path.resolve(o.runs ?? path.join(home, 'debug-runs')), folder = path.join(runs, runName()); let marks, add;
  try { marks = o.mark.map(marked); add = o.add.map((a) => added(a.replace(/=~(?=$|[\\/])/, `=${os.homedir()}`))); } catch (e) { stop(`debug: ${e.message}`); }
  try { tagsOf(o.tag.join(',')); } catch (e) { stop(`debug: ${e.message.replace('SW_DEBUG_TAGS', '--tag')}`); }
  // (a level that is none stops here, before anything is said of a run or sent)
  const level = o.level ?? 'run'; if (!LEVELS.includes(level)) stop(['trace', 'capture'].includes(level) ? `debug: --level ${level} is not there yet (docs/debug-runs.md, "Not there yet"): ${LEVELS.join(', ')}` : `debug: --level ${level}: ${LEVELS.join(', ')}`);
  if (level !== 'run' && o.outside) stop(`debug: --level ${level} is of an app on the native host: a program of this computer is not measured from the inside`);
  // what earlier runs could not send goes now, behind the app's start: each to the places it was started for, and to no other
  if (places.length) sendAll(runsIn(runs), (d) => meantOf(d, places) ?? [], {}, (d, s) => { if (s && (s.kept || s.refused)) say(`${sentLine(s)}  ${path.basename(d)}, an earlier run`); }).catch(() => {});
  if (!places.length) say(`debug: no place to send to (--to, or ${path.join(home, 'debug.json')}): the run is kept in ${folder}`);
  // (what the run says of itself comes once it has its end, before the places have all of it)
  const written = () => { try { for (const line of said(folder)) say(line); } catch (e) { say(`debug: ${e.message}`); } say(`debug: the run is in ${folder}`); };
  let r; try { r = await launch({ command: o.rest, folder, outside: !!o.outside, tags: o.tag.join(','), note: o.note ?? null, marks, add, places, most: seconds(o.most), part: part(), env: levelEnv(level, process.env), say, written }); } catch (e) { stop(`debug: ${e.message}`); }
  // (a program the app left behind still prints into this one: it stays for it, so that the other is not ended for printing to nobody)
  if (r.lingering) { say('debug: a program the app started still has its output open: this stays until that one ends (the run is whole; a Ctrl-C leaves)'); await r.lingering; }
  process.exit(r.signal || r.late ? 1 : r.code ?? 1);
} else if (verb === 'send') {
  if (!places.length) stop(`debug: no place to send to (--to, or ${path.join(home, 'debug.json')})`);
  const option = o.rest.find((f) => f.startsWith('--')); if (option) stop(`debug: ${option} comes before the folders`);
  for (const f of o.rest) if (!fs.existsSync(path.join(f, 'files', FIRST))) stop(`debug: ${f}: no debug run (files/${FIRST})`);
  // (a folder named here goes to every place; without one, each run not sent yet goes to the places it was started for. A place
  // that counts the files of a minute is waited out; one that does not answer is given ten seconds)
  const all = o.rest.length ? o.rest : runsIn(path.resolve(o.runs ?? path.join(home, 'debug-runs'))), folders = o.rest.length ? all : all.filter((d) => meantOf(d, places) !== null); let wrong = 0, kept = 0;
  // (a run nobody started for a place, one made by hand or kept for another computer, goes nowhere on its own)
  if (all.length > folders.length) say(`debug: ${all.length - folders.length} runs were started for no place and are not sent: node tools/debug.mjs send <its folder> sends one to every place`);
  await sendAll(folders, (d) => (o.rest.length ? places : meantOf(d, places) ?? []), { patience: 150_000, reach: 10_000 }, (d, s, e) => {
    if (e) { say(`debug: ${d}: ${e.message}`); wrong++; return; }
    if (s.kept || s.refused || s.left) say(`${sentLine(s)}  ${d}`); wrong += s.left + s.refused; kept += s.kept;
  });
  say(wrong ? 'debug: not all of it is sent' : kept ? 'debug: all of it is sent' : `debug: nothing to send (${folders.length} runs, each sent to its places already)`); process.exit(wrong ? 1 : 0);
} else if (verb === 'collect' && !o.rest.length) {
  const runs = path.resolve(o.runs ?? 'out/debug-collected'), port = Number(o.port ?? 8460); if (!(Number.isInteger(port) && port >= 0 && port < 65536)) stop(`debug: --port ${o.port}: a number below 65536`);
  // (a run's end is the last of it to come: what it says is shown then)
  const kept = ({ run, kind, name }) => { if (kind !== 'files' || name !== LAST) return; try { say(''); for (const line of said(path.join(runs, run), {}, { most: 32 << 20 })) say(line); } catch (e) { say(`debug: ${run}: ${e.message}`); } };
  const kits = path.resolve(o.kits ?? 'out/debug-kits');
  let server; try { server = collector({ runs, say, kept, hosts: o.host, others: beside({ kits, say }) }); } catch (e) { stop(`debug: ${runs}: ${e.message}`, 1); }
  server.on('error', (e) => stop(`debug: port ${port}: ${e.message}`, 1));
  server.listen(port, '127.0.0.1', () => {
    const at = server.address().port, own = (p) => { const u = new URL(p.url); return ['127.0.0.1', 'localhost', '[::1]'].includes(u.hostname) && Number(u.port || 80) === at; };
    say(`debug: collecting runs into ${runs}, at http://127.0.0.1:${at}`);
    say(`debug: for the computers of your tailnet: tailscale serve --bg --https=${at} http://127.0.0.1:${at}`);
    // (the places file of a developer may name this collector too, for the runs made here: it does not send to itself)
    const on = places.filter((p) => !own(p)); if (on.length) say(`debug: what comes is passed on to ${on.map((p) => p.name).join(', ')}`);
    if (fs.existsSync(kits)) say(`debug: the kits of ${kits} are handed out at /kits/`);
    // What has come is passed on, a run after the other. A place that says later is waited for (it counts the files of a minute),
    // for two minutes a run; a file that still could not go is tried again the next time round. A run that is whole there is
    // not looked at again; a place that does not know the key is not asked again
    const whole = new Set(), off = new Set(); let passing = false;
    if (on.length) setInterval(async () => {
      if (passing) return; passing = true;
      try {
        const todo = runsIn(runs).filter((d) => !whole.has(d)), tallies = new Map();
        await sendAll(todo, () => on.filter((p) => !off.has(p.name)), { patience: 120_000, reach: 10_000 }, (d, s, e) => {
          if (e) { say(`debug: ${path.basename(d)}: ${e.message}`); return; }
          tallies.set(d, [...(tallies.get(d) ?? []), s]); if (s.kept || s.refused) say(`${sentLine(s)}  ${path.basename(d)}`);
          if (away(s.why) && !off.has(s.place)) { off.add(s.place); say(`debug: nothing more is passed on to ${s.place} until this collector is started again`); }
        });
        for (const [d, sent] of tallies) if (sent.length === on.length && sent.every((s) => !s.left) && fs.existsSync(path.join(d, 'files', LAST))) whole.add(d);
      } catch (e) { say(`debug: ${e.message}`); }
      passing = false;
    }, Number(process.env.PISCO_DEBUG_PASS_MS) || 10_000);
  });
} else if (verb === 'steps' && o.rest.length) {
  const runs = path.resolve(o.runs ?? path.join(home, 'debug-runs')); let r;
  const option = o.rest.slice(1).find((x) => x.startsWith('--')); if (option) stop(`debug: ${option} comes before the steps file`);
  try { r = await runSteps({ plan: planOf(o.rest[0]), runs, places, only: o.rest.slice(1), say }); } catch (e) { stop(`debug: ${e.message}`); }
  say(`debug: the runs are in ${runs}; read them where they were sent with: node tools/debug-run.mjs --tag session=${r.session} <the collector's folder>`);
  // (programs the steps left behind still print into this one: it stays for them, as `run` does)
  if (r.lingering.length && !r.stopped) { say('debug: a program a step started still has its output open: this stays until that one ends (the runs are whole; a Ctrl-C leaves)'); await Promise.all(r.lingering); }
  process.exit(r.results.every((x) => x.ok) && !r.stopped ? 0 : 1);
} else if (verb === 'kit' && o.rest.length) {
  if (o.rest.length > 1) stop(o.rest.slice(1).some((x) => x.startsWith('--')) ? `debug: ${o.rest.slice(1).find((x) => x.startsWith('--'))} comes before the steps file` : 'debug: a kit is made of one steps file');
  const { makeKit, TARGETS } = await import('./debug/kit.mjs'); let k, plan;
  if (o.for && !Object.hasOwn(TARGETS, o.for)) stop(`debug: --for ${o.for}: ${Object.keys(TARGETS).join(', ')}`);
  try { plan = planOf(o.rest[0]); for (const t of o.to) placeAt(t.url); } catch (e) { stop(`debug: ${e.message}`); }
  try { k = await makeKit({ plan, ...(o.for ? { target: o.for } : {}), out: path.resolve(o.out ?? 'out/debug-kits'), node: o.node ?? 'own', addon: o.addon ?? null, to: o.to.map((t) => t.url), say }); } catch (e) { stop(`debug: ${e.message}`, 1); }
  const mb = (n) => `${(n / 2 ** 20).toFixed(1)} MiB`; say(`debug: the kit is ${k.archive} (${mb(k.bytes)}; ${mb(k.whole)} unpacked, in ${k.dir})`);
  if (k.lines.length) { say('debug: with a collector running here (node tools/debug.mjs collect), on the other computer:'); for (const l of k.lines) console.log(l); } else say('debug: without --to it sends nowhere: its runs stay in its folder');
} else stop(usage);
