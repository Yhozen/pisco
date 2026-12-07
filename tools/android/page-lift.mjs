// SPDX-License-Identifier: GPL-2.0-or-later
// tools/android/page-lift.mjs PROFILE LIFT_LOG CACHE OUT: the modules a page is given for an Android app, each image
// lifted with only the functions that ran. A training run (PISCO_PROFILE=1, its modules noting each function as it
// first runs, by its offset in the image, into SW_PROFILE=PROFILE; PISCO_LIFT_LOG=LIFT_LOG listing every module it
// loaded; tools/android/run-machine.sh keeps each image beside its lift in CACHE, PISCO_LIFT_KEEP) gives, for each
// image, the functions that ran, and an oat file's methods' catch blocks (all of a small oat file's code: WHOLE_MAX; a small library whole: WHOLE_NATIVE). Each is lifted again with those as its only entries (LIFT_ONLY: they and what they call directly) into
// OUT/<sha256>-<tools>.wasm, a recipe's `lifted` folder. A run up to a playing channel loaded 1,016 MB of modules
// lifted whole. JOBS as for tools/build-side.sh; the images are lifted one after the other.
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto'; import { execFileSync } from 'node:child_process';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '../..');
const [profile, liftLog, cache, out] = process.argv.slice(2);
if (!out) { console.error('usage: page-lift.mjs PROFILE LIFT_LOG CACHE OUT'); process.exit(2); }

// web/lift.mjs's: the tools' hash (a training run's is another), an ELF image's base
const tools = (() => { const h = crypto.createHash('sha256'); for (const f of ['target/release/lifter', 'rt/cpu.h']) h.update(fs.readFileSync(path.join(root, f))); return h.digest('hex').slice(0, 16); })();
// where its loadable segments end (offsets count in memory, not in the file)
const span = (image) => { const phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56); let end = 0n; for (let i = 0; i < n; i++) { const p = phoff + 56 * i; if (image.readUInt32LE(p) === 1) { const e = image.readBigUInt64LE(p + 16) + image.readBigUInt64LE(p + 40); if (e > end) end = e; } } return end; };
// web/lift.mjs codeHash: the name of the files an image's starts are kept in beside its lifts (CACHE/<hash>.catches:
// each catch block of an oat file with its method's start, tools/android/oat-starts.mjs)
function codeHash(image) {
  const h = crypto.createHash('sha256'), phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56);
  for (let i = 0; i < n; i++) { const p = phoff + 56 * i; if (image.readUInt32LE(p) === 1 && (image.readUInt32LE(p + 4) & 1)) { const off = Number(image.readBigUInt64LE(p + 8)), sz = Number(image.readBigUInt64LE(p + 32)); h.update(image.subarray(off, off + sz)); } }
  return 'code-' + h.digest('hex').slice(0, 32);
}
// the function starts a library's .eh_frame_hdr lists (its search table: every function with unwind information,
// those only reached through a pointer too, a callback, which a lift that follows the code does not find). The machine
// zeroes the header's type in the image it hands over (rt/microvm-x64/run.c) and leaves its address unmoved: it is
// found by its first bytes (version 1, then the encodings the linkers write) at that address moved by the first
// segment's
function fdeStarts(image) {
  const phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56), loads = [];
  for (let i = 0; i < n; i++) { const p = phoff + 56 * i; if (image.readUInt32LE(p) === 1) loads.push({ off: Number(image.readBigUInt64LE(p + 8)), va: Number(image.readBigUInt64LE(p + 16)), fs: Number(image.readBigUInt64LE(p + 32)) }); }
  const at = (va) => { for (const l of loads) if (va >= l.va && va < l.va + l.fs) return l.off + (va - l.va); return -1; };
  for (let i = 0; i < n; i++) {
    const p = phoff + 56 * i, t = image.readUInt32LE(p); if (t !== 0x6474e550 && t !== 0) continue;
    let va = Number(image.readBigUInt64LE(p + 16)); if (t === 0 && loads.length && va < loads[0].va) va += loads[0].va;
    const o = at(va); if (o < 0 || o + 12 > image.length) continue;
    // version 1; eh_frame_ptr pcrel|sdata4 (0x1b); fde_count udata4 (0x03); table datarel|sdata4 (0x3b)
    if (image[o] !== 1 || image[o + 1] !== 0x1b || image[o + 2] !== 0x03 || image[o + 3] !== 0x3b) continue;
    const count = image.readUInt32LE(o + 8), starts = [];
    if (o + 12 + 8 * count > image.length) continue;
    for (let k = 0; k < count; k++) starts.push(va + image.readInt32LE(o + 12 + 8 * k));
    return starts;
  }
  return [];
}
// the bytes of its executable segments (a library's span may be mostly zeroed data)
const codeSize = (image) => { const phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56); let c = 0; for (let i = 0; i < n; i++) { const p = phoff + 56 * i; if (image.readUInt32LE(p) === 1 && (image.readUInt32LE(p + 4) & 1)) c += Number(image.readBigUInt64LE(p + 32)); } return c; };
const imageBase = (image) => { const phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56); for (let i = 0; i < n; i++) { const p = phoff + 56 * i; if (image.readUInt32LE(p) === 1) return image.readBigUInt64LE(p + 16); } return 0n; };

const WHOLE_MAX = +(process.env.WHOLE_MAX ?? 10000);   // (an oat file with at most this many starts is lifted with all of them)
const WHOLE_NATIVE = +(process.env.WHOLE_NATIVE ?? 2 << 20);   // (a library with no more code than this is lifted whole)
const shas = new Map();   // the first 16 hex digits of an image's key (a module's name) -> the key
for (const line of fs.readFileSync(liftLog, 'utf8').split('\n')) { const sha = line.split(' ')[0]; if (/^[0-9a-f]{64}$/.test(sha)) shas.set(sha.slice(0, 16), sha); }
const ran = new Map();    // an image's key -> the addresses of its functions that ran
for (const line of fs.readFileSync(profile, 'utf8').split('\n')) {
  const m = line.match(/^p_([0-9a-f]{16})\S* ([0-9a-f]+)$/); if (!m) continue;
  const sha = shas.get(m[1]); if (!sha) continue;
  if (!ran.has(sha)) ran.set(sha, new Set()); ran.get(sha).add(m[2]);
}
fs.mkdirSync(out, { recursive: true });
let total = 0, n = 0;
for (const [sha, fns] of ran) {
  const elf = path.join(cache, `${sha}.elf`), wasm = path.join(out, `${sha}-${tools}.wasm`);
  if (!fs.existsSync(elf)) { console.log(`${sha.slice(0, 16)}: no image kept beside its lift (${elf}): left out`); continue; }
  // (the profile notes each function's offset in its image: SW_PROFILE, rt/microvm-x64/run.c rt_prof_fn)
  const image = fs.readFileSync(elf), base = imageBase(image);
  // a method that ran, its catch blocks too: the runtime enters one when an exception is caught there, which a
  // training run may never have done (the page's run met them where Node's met none)
  const code = path.join(cache, codeHash(image)); let added = 0;
  if (fs.existsSync(code + '.catches')) for (const line of fs.readFileSync(code + '.catches', 'utf8').split('\n')) { const [m, c] = line.split(' '); if (c && fns.has(m) && !fns.has(c)) { fns.add(c); added++; } }
  // a small oat file (the core library's: boot.oat, okhttp), all of it: its methods are reached through virtual calls
  // no training run can foresee (a toString when a message is built), and it is a small part of the whole
  const all = fs.existsSync(code + '.offsets') ? fs.readFileSync(code + '.offsets', 'utf8').split('\n').filter(Boolean) : [];
  if (all.length && all.length <= WHOLE_MAX) for (const o of all) if (!fns.has(o)) { fns.add(o); added++; }
  // a small library (not an oat file: the lifter finds its functions itself), all of it: which of them a run calls
  // depends on its timing (a graphics library's), and the page's differs from any training run's
  const oat = image.length > 0x1004 && image.toString('latin1', 0x1000, 0x1004) === 'oat\n';
  const whole = !oat && codeSize(image) <= WHOLE_NATIVE;
  if (whole) for (const a of fdeStarts(image)) { const o = (BigInt(a) - base).toString(16); if (!fns.has(o)) { fns.add(o); added++; } }
  const entries = [...fns].map((o) => BigInt('0x' + o)).filter((o) => o < span(image) - base).map((o) => (base + o).toString(16));
  if (!fs.existsSync(wasm)) {
    const list = path.join(out, `${sha}.entries`); fs.writeFileSync(list, entries.join('\n') + '\n');
    const t0 = Date.now();
    execFileSync(path.join(root, 'tools/build-side.sh'), [elf, `p_${sha.slice(0, 16)}`, wasm, '@' + list], { stdio: ['ignore', 'ignore', 'inherit'],
      env: { ...process.env, PISCO_PROFILE: '', LIFT_ONLY: whole ? '' : '1', SPLIT: String(Math.max(1, Math.min(Math.ceil(image.length / 262144), Math.ceil(entries.length / 300)))) } });
    fs.rmSync(list);
    console.log(`${sha.slice(0, 16)}: ${whole ? 'whole, ' : ''}${entries.length} functions ran (${added} more: catch blocks of methods that ran, all of a small oat file, or a library's unwind table), lifted in ${((Date.now() - t0) / 1000).toFixed(1)} s`);
  }
  total += fs.statSync(wasm).size; n++;
}
console.log(`${n} modules, ${(total / 1e6).toFixed(1)} MB, in ${out}`);
