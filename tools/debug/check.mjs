// SPDX-License-Identifier: GPL-2.0-or-later
// tools/debug/check.mjs: a program run many times, right each time it prints the expected lines and ends with 0 (a kit's check,
// docs/debug-runs.md#a-kit).
//   node tools/debug/check.mjs --expect <file> [--times <n>] [--lines <pattern>] [--most <seconds>] <program> [arguments]
// Of what the program prints, the lines the pattern finds are compared with the file's; without a pattern, every line: those of
// its output first, then those of its errors, each in the order they came (the two come through two pipes, and are in no order
// with each other). What it prints goes on as it is. After each time a line says right or wrong, and the last line how many
// were right. --most: a time that takes longer is ended, and is wrong. Ends with 0 when all were right, with 1 when not, with 127
// when the program did not start.
import { spawn } from 'node:child_process'; import fs from 'node:fs'; import { fileURLToPath } from 'node:url';

export const linesOf = (text, pattern = null) => text.replace(/^\uFEFF/, '').split(/\r?\n/).filter((l) => l && (!pattern || pattern.test(l))).join('\n');
// One time: { code, signal, text }, { failed } when it did not start, late: true when it was ended
export function once(command, { most = 0, out = process.stdout, err = process.stderr, env = process.env } = {}) {
  return new Promise((done) => {
    let late = false; const text = { 1: '', 2: '' }, c = spawn(command[0], command.slice(1), { stdio: ['ignore', 'pipe', 'pipe'], env });
    const t = most ? setTimeout(() => { late = true; c.kill('SIGKILL'); }, most * 1000) : null;
    c.stdout.setEncoding('utf8').on('data', (s) => { text[1] += s; out.write(s); }); c.stderr.setEncoding('utf8').on('data', (s) => { text[2] += s; err.write(s); });
    c.on('error', (e) => { clearTimeout(t); done({ failed: e.message }); }); c.on('close', (code, signal) => { clearTimeout(t); done({ code, signal, text: `${text[1]}\n${text[2]}`, late }); });
  });
}
export async function check({ times = 1, expected, pattern = null, most = 0, command, say = (s) => console.log(s), run = once }) {
  let right = 0; const want = linesOf(expected);
  for (let k = 1; k <= times; k++) {
    const r = await run(command, { most });
    if (r.failed) { say(`check: ${command[0]} did not start: ${r.failed}`); return { right, times, code: 127 }; }
    const same = linesOf(r.text, pattern) === want, ok = same && r.code === 0 && !r.late; if (ok) right++;
    say(`check: ${k} of ${times}: ${ok ? 'right' : `wrong (${r.late ? `ended after ${most} s` : same ? `it ended ${r.signal ? `by ${r.signal}` : `with ${r.code}`}` : 'not the expected lines'})`}`);
  }
  say(`check: ${right} of ${times} right`); return { right, times, code: right === times ? 0 : 1 };
}

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const a = process.argv.slice(2), o = {}, stop = (line) => { console.error(line); process.exit(2); };
  while (/^--(expect|times|lines|most)$/.test(a[0] ?? '')) o[a.shift().slice(2)] = a.shift();
  if (!o.expect || !a.length) stop('node tools/debug/check.mjs --expect <file> [--times <n>] [--lines <pattern>] [--most <seconds>] <program> [arguments]');
  let expected, pattern; try { expected = fs.readFileSync(o.expect, 'utf8'); pattern = o.lines ? new RegExp(o.lines) : null; } catch (e) { stop(`check: ${e.message}`); }
  const times = Number(o.times ?? 1), most = Number(o.most ?? 0); if (!(Number.isInteger(times) && times >= 1) || !(most >= 0)) stop('check: --times is a count, --most is seconds');
  process.exit((await check({ times, expected, pattern, most, command: a })).code);
}
