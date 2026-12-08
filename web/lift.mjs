// SPDX-License-Identifier: GPL-2.0-or-later
// Programs lifted when they first run (Node only: it needs the lifter and wasi-sdk). When a machine (rt/microvm-x64)
// meets a program no module of its holds, at the program's entry point, it rebuilds the program's ELF from memory
// (its headers and segments, as the kernel loaded them from wherever the file was) and hands it to the host. This
// lifts it into a module of its own (tools/build-side.sh, cached in out/lift-cache by the image's (imageKey) and the tools': the
// lifter and rt/cpu.h, which make its code) and loads it
// (web/side.mjs). Seconds for a small program the first time, nothing the next.
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto'; import { execFileSync } from 'node:child_process';
import { loadSide, imageKeyParts } from './side.mjs';
const root = path.resolve(path.dirname(new URL(import.meta.url).pathname), '..');

// what makes a lift's code besides the image: another lifter, or another rt/cpu.h, makes another module
const toolsHash = () => {
  const h = crypto.createHash('sha256');
  for (const f of ['target/release/lifter', 'rt/cpu.h']) { try { h.update(fs.readFileSync(path.join(root, f))); } catch {} }
  if (process.env.PISCO_PROFILE) h.update('profile');   // a training run's modules are others
  return h.digest('hex').slice(0, 16);
};

// the hash of an ELF image's executable segments (its code, whatever its data holds)
function codeHash(image) {
  const h = crypto.createHash('sha256'), phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56);
  for (let i = 0; i < n; i++) {
    const p = phoff + 56 * i;
    if (image.readUInt32LE(p) === 1 && (image.readUInt32LE(p + 4) & 1)) { const off = Number(image.readBigUInt64LE(p + 8)), sz = Number(image.readBigUInt64LE(p + 32)); h.update(image.subarray(off, off + sz)); }
  }
  return 'code-' + h.digest('hex').slice(0, 32);
}
// where an ELF image is: its first loadable segment's address
const imageBase = (image) => { const phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56); for (let i = 0; i < n; i++) { const p = phoff + 56 * i; if (image.readUInt32LE(p) === 1) return image.readBigUInt64LE(p + 16); } return 0n; };
// what a lift is kept by (web/side.mjs imageKeyParts)
// an ART oat file: its oat header (symbol oatdata) on the page after the ELF header's, as ART 13 writes them
const isOat = (image) => image.length > 0x1004 && image.toString('latin1', 0x1000, 0x1004) === 'oat\n';
const PISCO_TAG = (sha) => `the image sha256 ${sha.slice(0, 16)}`;
const imageKey = (image) => { const h = crypto.createHash('sha256'); for (const p of imageKeyParts(image)) h.update(p); return h.digest('hex'); };
export function programImage({ instance, memory, log }) {
  const tried = new Set(); let tools = null;
  // the lift itself (tools/build-side.sh), unless its module is there: entries, the function starts it is told of;
  // only: only what they reach (LIFT_ONLY)
  const lift = (image, sha, dir, name, wasm, entries, only, what) => {
    if (fs.existsSync(wasm)) return true;
    const len = image.length, tmp = path.join(dir, `${sha}.elf`); fs.writeFileSync(tmp, image);
    log(`lifting ${what} (${len} bytes, sha256 ${sha.slice(0, 16)})`); const t0 = Date.now();
    const list = tmp.replace(/\.elf$/, '.entries'); fs.writeFileSync(list, entries.join('\n') + '\n');
    const args = [tmp, name, wasm, '@' + list];
    // a piece of C per 256 KB of image (clang's memory); a part from a few functions, fewer
    const pieces = Math.max(1, Math.min(Math.max(4, Math.ceil(len / 262144)), only ? Math.ceil(entries.length / 300) : Infinity));
    try { execFileSync(path.join(root, 'tools/build-side.sh'), args, { stdio: ['ignore', 'ignore', 'inherit'], env: { ...process.env, PISCO_OBJ_CACHE: path.join(dir, 'obj'), ...(only ? { LIFT_ONLY: '1' } : {}), SPLIT: process.env.SPLIT || String(pieces) } }); }
    catch { log(`could not lift it (sha256 ${sha.slice(0, 16)}: the image is kept, ${tmp})`); return false; }
    if (!process.env.PISCO_LIFT_KEEP) { fs.rmSync(tmp, { force: true }); fs.rmSync(list, { force: true }); }   // PISCO_LIFT_KEEP=1: the image and its entries stay beside its module
    log(`lifted it in ${((Date.now() - t0) / 1000).toFixed(1)} s (out/lift-cache)`);
    return true;
  };
  // The machine meets an image first where it runs first: a program's entry, a library's constructor. What is lifted
  // then is a part of it: the functions from there and what they call (lifter --only), `<name>_part`; many of the
  // libraries a process maps run their constructors and nothing else. When code of the image that the part does
  // not hold runs, the machine asks again for the whole image (the top bit of nfns). PISCO_LIFT_WHOLE=1: whole at once.
  return (addr, len, fns, nfns) => {
    const miss = !!(nfns & 0x80000000); nfns &= 0x7fffffff;
    const image = Buffer.from(new Uint8Array(memory.buffer, addr >>> 0, len >>> 0));
    // ART's compiled code (an oat file) is thousands of methods that call each other through their ArtMethods: it is
    // lifted in parts only, a part from each method met that no part holds. Lifted whole, boot-framework.oat's
    // 7.8 MB of code was a module of 252 MB, and the boot image's and the app's modules took Node past 7 GB.
    const oat = isOat(image);
    // the functions its dynamic symbols name (the machine read them): function starts the lifter is told of; the
    // last is where the machine met the image
    const entries = [...new BigUint64Array(memory.buffer.slice(fns >>> 0, (fns >>> 0) + 8 * nfns))].map((v) => v.toString(16));
    const sha = imageKey(image);
    // PISCO_LIFTED=<folder>: only the modules there (<sha256>-<tools>.wasm, tools/android/page-lift.mjs), nothing
    // lifted, as in a page: what they lack is a program the machine cannot run. PISCO_LIFTED_LEARN=<file>: what they
    // lack is noted there instead, in SW_PROFILE's form (its module and its offset in the image), and that image is
    // lifted in parts from then on, so that each function it lacks is met and noted: one run finds all the gaps
    const learn = process.env.PISCO_LIFTED && process.env.PISCO_LIFTED_LEARN;
    const note = () => { const line = `p_${sha.slice(0, 16)} ${(BigInt('0x' + entries[entries.length - 1]) - imageBase(image)).toString(16)}\n`;
      if (!fs.existsSync(learn) || !fs.readFileSync(learn, 'utf8').includes(line)) fs.appendFileSync(learn, line); tried.add(`learn ${sha}`); };
    const learning = !!(learn && tried.has(`learn ${sha}`));
    // (by the image and where it is: a library may be mapped twice, in two of the linker's namespaces, and each
    // mapping is given the module, moved there)
    const here = `lifted ${sha} ${imageBase(image).toString(16)}`;
    if (process.env.PISCO_LIFTED && !learning) {
      if (tried.has(here)) {
        if (!learn) { log(`no module of ${PISCO_TAG(sha)} holds 0x${entries[entries.length - 1]} (PISCO_LIFTED)`); return 0; }
        note();
      } else {
        tried.add(here);
        const f = fs.readdirSync(process.env.PISCO_LIFTED).find((n) => n.startsWith(sha + '-') && n.endsWith('.wasm'));
        if (f) { loadSide(fs.readFileSync(path.join(process.env.PISCO_LIFTED, f)), instance, memory, `p_${sha.slice(0, 16)}`); return 1; }
        log(`no module for ${PISCO_TAG(sha)} in PISCO_LIFTED`);
        if (!learn) return 0;
        note();
      }
    } else if (learning) note();
    const whole = (miss && !oat && !tried.has(`learn ${sha}`)) || !!process.env.PISCO_LIFT_WHOLE;
    tools ??= toolsHash();
    const dir = process.env.PISCO_LIFT_CACHE ? path.resolve(process.env.PISCO_LIFT_CACHE) : path.join(root, 'out/lift-cache');
    fs.mkdirSync(dir, { recursive: true });
    const met = entries[entries.length - 1];
    // (where the image is this time: a library is mapped elsewhere from run to run, and its lifted code is moved
    // wherever it is, rt/microvm-x64/run.c; what is kept of an address is its offset in the image)
    const base = imageBase(image), off = (a) => (BigInt('0x' + a) - base).toString(16), at = (o) => (base + BigInt('0x' + o)).toString(16);
    // function starts its lifts did not find, found by running it (a switch's case past the bound the lifter saw):
    // kept by the image's code (its executable segments: the same library with other data), told to every lift
    const code = codeHash(image), extraFile = path.join(dir, `${code}.offsets`);
    const extra = new Set(fs.existsSync(extraFile) ? fs.readFileSync(extraFile, 'utf8').split('\n').filter(Boolean) : []);
    if (whole && met && !extra.has(off(met))) { extra.add(off(met)); fs.writeFileSync(extraFile, [...extra].join('\n') + '\n'); }
    const extraKey = extra.size ? '-' + crypto.createHash('sha256').update([...extra].sort().join(',')).digest('hex').slice(0, 8) : '';
    entries.push(...[...extra].map(at).filter((e) => !entries.includes(e)));
    const full = path.join(dir, `${sha}-${tools}${extraKey}.wasm`);
    const part = !whole && met && (oat || tried.has(`learn ${sha}`) || (!fs.existsSync(full) && len < 1.5e6));   // (a large library's part from one function is most of it: whole at once)
    const name = `p_${sha.slice(0, 16)}${part ? (oat || tried.has(`learn ${sha}`) ? `_at_${off(met)}` : '_part') : ''}`, wasm = part ? path.join(dir, `${sha}-${tools}-at-${off(met)}.wasm`) : full;
    // (asked once for each: a library can be mapped twice, in two of the linker's namespaces, and each copy has a
    // module of its own, moved to where it is)
    const key = `${sha} ${base.toString(16)} ${part ? off(met) : 'whole' + extraKey}`;
    // An oat file's methods met in earlier runs (code-<hash>.met) are lifted together, once, when the image is
    // first met: one module, instead of a part for each again.
    const metFile = path.join(dir, `${code}.met`);
    if (oat && !miss && !whole && fs.existsSync(metFile)) {
      const offs = [...new Set(fs.readFileSync(metFile, 'utf8').split('\n').filter(Boolean))].sort();
      const mk = crypto.createHash('sha256').update(offs.join(',')).digest('hex').slice(0, 8), mkey = `${sha} ${base.toString(16)} met-${mk}`;
      if (offs.length && !tried.has(mkey)) {
        tried.add(mkey);
        const mw = path.join(dir, `${sha}-${tools}-met-${mk}.wasm`);
        if (lift(image, sha, dir, `p_${sha.slice(0, 16)}_met`, mw, offs.map(at), true, `an oat file's ${offs.length} methods met in earlier runs`)) {
          loadSide(fs.readFileSync(mw), instance, memory, `p_${sha.slice(0, 16)}_met`);
          if (process.env.PISCO_LIFT_LOG) fs.appendFileSync(process.env.PISCO_LIFT_LOG, `${sha} met ${mw}\n`);
          return 1;
        }
      }
    }
    if (tried.has(key)) return 0; tried.add(key);
    if (oat && part) fs.appendFileSync(metFile, off(met) + '\n');
    if (!lift(image, sha, dir, name, wasm, part ? [met] : entries, part, part ? `a part of a program met when it first ran, from 0x${met}` : 'a program met when it first ran')) return 0;
    loadSide(fs.readFileSync(wasm), instance, memory, name);
    // PISCO_LIFT_LOG=<file>: each module a run loads, a line (its key, whether a part, its file): what an image of
    // the app needs lifted ahead for the page (tools/android/lifted.mjs)
    if (process.env.PISCO_LIFT_LOG) fs.appendFileSync(process.env.PISCO_LIFT_LOG, `${sha} ${part ? 'part' : 'whole'} ${wasm}\n`);
    return 1;
  };
}
