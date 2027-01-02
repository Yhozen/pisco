// SPDX-License-Identifier: GPL-2.0-or-later
// node tools/perf/page-ab.mjs <game.json> <ref> [<ref>] [--rounds N] [--secs S]: a game's frames a second in Chrome on this
// machine's GPU, with the page's code (web/, tools/) of two versions, in turn: a, b, b, a, ... The game is not built again.
//   <ref>      a commit, branch or tag; `.` (the default of the second): this checkout as it is
//   --rounds   runs of each (default 2); --secs: seconds measured a run (default 60)
//   game.json  how this machine starts the game and comes to the place that is measured. It names a person's own files,
//              so it is not kept in the repository:
//     { "app": ["<folder>/app.wasm", "<folder>/game.exe", "-an-argument"], or ["<image folder>"],
//       "env": { "CHROME": "...", "SW_DISPLAY": "1920x1080@60" },      more of tools/run-chrome.mjs's
//       "way": [ { "until": { "fps": [5, 999], "draws": [1, 9999] }, "act": "tap Enter", "every": 1 },
//                { "do": "tap Enter ; wait 7000" } ] }
//              A step waits until a second has as many frames and draws a frame as `until` says (`limit` seconds at most, 300 by
//              default), doing `act` each `every` seconds meanwhile; or does `do`. Both are commands of tools/steer.mjs.
// What is measured begins when the way's last step is done: take a place where the game does the same each time. The
// draws a frame are said beside the speed: two versions that draw unlike amounts are not compared. Each run has a browser
// profile of its own version's, kept for the next (a run before the first round fills it, and is not counted).
// Nothing else should run: GPU=host takes this machine's own GPU. Runs go to out/perf/page/runs.jsonl.
import { spawn, execFileSync } from 'node:child_process'; import fs from 'node:fs'; import path from 'node:path'; import os from 'node:os'; import { fileURLToPath } from 'node:url';
const args = process.argv.slice(2), option = (n, or) => { const i = args.indexOf(n); return i < 0 ? or : +args.splice(i, 2)[1]; }, rounds = option('--rounds', 2), secs = option('--secs', 60);
const [file, ...refs] = args; if (!file || !refs.length || refs.length > 2) { console.error('usage: node tools/perf/page-ab.mjs <game.json> <ref> [<ref>] [--rounds N] [--secs S]'); process.exit(2); }
if (refs.length === 1) refs.push('.');
const root = fileURLToPath(new URL('../..', import.meta.url)), game = JSON.parse(fs.readFileSync(file, 'utf8')), out = path.join(root, 'out/perf/page'), sleep = (ms) => new Promise((r) => setTimeout(r, ms));
fs.mkdirSync(out, { recursive: true });
const git = (...a) => execFileSync('git', ['-C', root, ...a], { maxBuffer: 2 ** 30 }), home = (s) => s.replace(/^~(?=\/)/, os.homedir());
// a version's tree: its web/ and tools/, with the app's folder linked below it (the page's server serves only its own tree)
const link = (to, at) => { fs.rmSync(at, { force: true }); fs.symlinkSync(to, at); };
function tree(ref) {
  const id = ref === '.' ? 'here' : git('rev-parse', '--short=8', `${ref}^{commit}`).toString().trim(), at = path.join(out, id);
  if (ref !== '.' && !fs.existsSync(path.join(at, 'whole'))) { fs.mkdirSync(at, { recursive: true }); execFileSync('tar', ['x', '-C', at], { input: git('archive', id, 'web', 'tools') }); fs.writeFileSync(path.join(at, 'whole'), ''); }
  if (ref !== '.' && fs.existsSync(path.join(root, 'web/dxil')) && !fs.existsSync(path.join(at, 'web/dxil'))) link(path.join(root, 'web/dxil'), path.join(at, 'web/dxil'));
  return { id, at: ref === '.' ? root : at };
}
const middle = (l) => { const s = [...l].sort((a, b) => a - b), k = s.length >> 1; return s.length & 1 ? s[k] : (s[k - 1] + s[k]) / 2; };
// (the run that is open: ended too when this is, by Ctrl-C or by who started it. The runner ends its browser by itself when it is asked to stop)
let open = null; for (const s of ['SIGINT', 'SIGTERM', 'SIGHUP']) process.on(s, async () => { if (open) { open.kill('SIGINT'); await new Promise((r) => { open.on('exit', r); setTimeout(r, 20000); }); } process.exit(130); });
async function run(v, name) {
  const app = game.app.map(home).map((x, i, l) => (i < (l[0].endsWith('.wasm') ? 2 : 1) ? path.resolve(x) : x)), log = path.join(out, `${name}.log`), stem = path.basename(file, '.json');
  if (app[0].endsWith('.wasm')) { fs.mkdirSync(path.join(v.at, 'out'), { recursive: true }); link(path.dirname(path.resolve(app[0])), path.join(v.at, 'out', `ab-${stem}`)); app[0] = `out/ab-${stem}/${path.basename(app[0])}`; }
  const env = Object.fromEntries(Object.entries(game.env ?? {}).map(([k, x]) => [k, home(String(x))])), fd = fs.openSync(log, 'w');
  const p = spawn('node', ['tools/run-chrome.mjs', ...app], { cwd: v.at, detached: true, stdio: ['ignore', fd, fd], env: { ...process.env, GPU: 'host', STEER: '1', TIMEOUT: '1800', CHROME_PROFILE: path.join(out, `profile-${stem}-${v.id}`), PORT: '8541', ...env } });
  open = p; const ended = new Promise((r) => p.on('exit', r)); let over = false; ended.then(() => { over = true; });
  try {
    let port; for (let k = 0; k < 120 && !port && !over; k++) { await sleep(1000); port = /steer: DevTools port (\d+)/.exec(fs.readFileSync(log, 'utf8'))?.[1]; } if (!port) throw new Error(`no page: ${log}`);
    const steer = (c) => execFileSync('node', [path.join(root, 'tools/steer.mjs'), port, c], { stdio: ['ignore', 'pipe', 'pipe'] }).toString();
    const look = async () => { for (let k = 0; ; k++) try { return JSON.parse(steer('eval [window.swGpu?.presents ?? 0, window.swGpu?.draws ?? 0, performance.now(), window.swGpu?.errors?.count ?? 0]').trim().split('\n').pop().replace(/^[^[]*/, '')); } catch (e) { if (k > 4 || over) throw e; await sleep(1000); } };   // (a page that is just being opened says nothing)
    const second = async (ms) => { const a = await look(); await sleep(ms); const b = await look(), n = b[0] - a[0], s = (b[2] - a[2]) / 1000; return { fps: n / s, draws: n ? (b[1] - a[1]) / n : 0, errors: b[3] }; };
    for (const [i, step] of (game.way ?? []).entries()) {
      if (step.do) { steer(step.do); continue; }
      const end = Date.now() + 1000 * (step.limit ?? 300); for (let k = 0; ; k++) {
        const s = await second(1000); if (Object.entries(step.until).every(([w, [from, to]]) => s[w] >= from && s[w] <= to)) break;
        if (over || Date.now() > end) throw new Error(`step ${i + 1} of the way never came (${s.fps.toFixed(0)} frames a second, ${s.draws.toFixed(0)} draws): ${log}`);
        if (step.act && k % (step.every ?? 1) === (step.every ?? 1) - 1) steer(step.act);
      }
    }
    const parts = []; for (let k = 0; k < secs; k += 10) parts.push(await second(1000 * Math.min(10, secs - k)));
    const mean = (w) => parts.reduce((t, x) => t + x[w], 0) / parts.length, r = { version: v.id, name, when: new Date().toISOString(), fps: +mean('fps').toFixed(2), least: +Math.min(...parts.map((x) => x.fps)).toFixed(1), draws: Math.round(mean('draws')), errors: parts.at(-1).errors };
    fs.appendFileSync(path.join(out, 'runs.jsonl'), JSON.stringify(r) + '\n'); return r;
  } finally {
    // (the runner, which ends the browser it started)
    for (const s of ['SIGINT', 'SIGTERM']) { if (over) break; p.kill(s); await Promise.race([ended, sleep(25000)]); } open = null; if (!over) console.log(`the runner (process ${p.pid}) did not end`);
    fs.closeSync(fd); await sleep(4000);
  }
}
const a = tree(refs[0]), b = tree(refs[1]), got = new Map([[a, []], [b, []]]), stamp = Date.now().toString(36);
const say = (r, what) => console.log(`${r.version.padEnd(8)} ${what.padEnd(7)} ${r.fps.toFixed(1)} frames a second, ${r.least} in the slowest 10 s, ${r.draws} draws a frame, ${r.errors} WebGPU errors`);
for (const v of [a, b]) say(await run(v, `${stamp}-${v.id}-first`), 'first');
for (let k = 0; k < rounds; k++) for (const v of k & 1 ? [b, a] : [a, b]) { const r = await run(v, `${stamp}-${v.id}-${k + 1}`); got.get(v).push(r); say(r, `run ${k + 1}`); }
const [x, y] = [a, b].map((v) => ({ fps: middle(got.get(v).map((r) => r.fps)), draws: middle(got.get(v).map((r) => r.draws)), spread: Math.max(...got.get(v).map((r) => r.fps)) / Math.min(...got.get(v).map((r) => r.fps)) - 1 }));
const more = y.fps / x.fps - 1, noise = Math.max(x.spread, y.spread), like = Math.abs(y.draws / x.draws - 1) < 0.05;
console.log(`${b.id} against ${a.id}: ${(100 * more).toFixed(1)} % (${x.fps.toFixed(1)} and ${y.fps.toFixed(1)} frames a second; ${rounds > 1 ? `runs of one version differ by up to ${(100 * noise).toFixed(1)} %` : 'one run each: how much two runs of one version differ is not known'})${!like ? `: NOT COMPARED, ${x.draws} and ${y.draws} draws a frame` : rounds > 1 && Math.abs(more) <= noise ? ': no difference that can be told from the runs' : ''}`);
process.exit(like ? 0 : 1);
