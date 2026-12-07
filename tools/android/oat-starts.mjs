// SPDX-License-Identifier: GPL-2.0-or-later
// tools/android/oat-starts.mjs CACHE OAT=OATDUMP...: every compiled method's start in an oat file (boot*.oat, an
// app's odex), and every catch block's, told to the lifter ahead of the run. Each argument is the oat file and
// oatdump's listing of it (`oatdump --oat-file=F`, run in the image's root: tools/android/oat-starts.sh). A catch
// block is entered from the runtime when an exception is caught, at a native pc inside its method: oatdump prints
// it among the method's stack maps (`StackMap[i] (native_pc=0x..., ..., Catch)`, with the disassembly only).
// Each catch block with its method's start goes into CACHE/code-<hash>.catches. The starts go into CACHE/code-<hash>.offsets, the file web/lift.mjs keeps the function starts a run found in, by
// the hash of the image's executable segments. Without them, each method met that no lift held made the whole oat
// lifted again (boot.oat 701 times in one run); with them, one lift of each oat holds all its methods.
// An oat file's code offsets count from its symbol oatdata, which is at the image's offset 0x1000 in every oat file
// ART 13 writes; this is checked, not assumed.
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto'; import readline from 'node:readline';

const [cache, ...pairs] = process.argv.slice(2);
if (!cache || !pairs.length) { console.error('usage: oat-starts.mjs CACHE OAT=OATDUMP...'); process.exit(2); }

// web/lift.mjs codeHash: the hash of the image's executable segments
function codeHash(image) {
  const h = crypto.createHash('sha256'), phoff = Number(image.readBigUInt64LE(32)), n = image.readUInt16LE(56);
  for (let i = 0; i < n; i++) {
    const p = phoff + 56 * i;
    if (image.readUInt32LE(p) === 1 && (image.readUInt32LE(p + 4) & 1)) { const off = Number(image.readBigUInt64LE(p + 8)), sz = Number(image.readBigUInt64LE(p + 32)); h.update(image.subarray(off, off + sz)); }
  }
  return 'code-' + h.digest('hex').slice(0, 32);
}
// the value of a dynamic symbol (oatdata), from .dynsym and .dynstr found by the section headers
function symbol(image, want) {
  const shoff = Number(image.readBigUInt64LE(40)), n = image.readUInt16LE(60), sec = [];
  for (let i = 0; i < n; i++) { const s = shoff + 64 * i; sec.push({ type: image.readUInt32LE(s + 4), off: Number(image.readBigUInt64LE(s + 24)), size: Number(image.readBigUInt64LE(s + 32)), link: image.readUInt32LE(s + 40) }); }
  const dynsym = sec.find((s) => s.type === 11); if (!dynsym) return null;
  const str = sec[dynsym.link];
  for (let o = dynsym.off; o < dynsym.off + dynsym.size; o += 24) {
    const name = image.readUInt32LE(o), end = image.indexOf(0, str.off + name);
    if (image.toString('latin1', str.off + name, end) === want) return Number(image.readBigUInt64LE(o + 8));
  }
  return null;
}

fs.mkdirSync(cache, { recursive: true });
for (const pair of pairs) {
  const [oat, dump] = pair.split('=');
  const image = fs.readFileSync(oat), oatdata = symbol(image, 'oatdata');
  if (oatdata === null) { console.error(`${oat}: no symbol oatdata, not an oat file`); process.exit(1); }
  const starts = new Set(), of = []; let catches = 0, header = false, method = 0;
  // each method's code, its catch blocks, and (boot.oat) the trampolines its header names: JNI lookup, generic
  // JNI, resolution, ... (the offset on the line after the name). The listing is hundreds of MB: read by lines.
  for await (const line of readline.createInterface({ input: fs.createReadStream(dump), crlfDelay: Infinity })) {
    let m, o = 0;
    if (header && (m = line.match(/^0x([0-9a-f]+)$/))) o = parseInt(m[1], 16);
    else if ((m = line.match(/CODE: \(code_offset=0x([0-9a-f]+) size=\d+/))) { o = parseInt(m[1], 16); method = o; }
    else if ((m = line.match(/StackMap\[\d+\] \(native_pc=0x([0-9a-f]+),.*, Catch\)/))) { o = parseInt(m[1], 16); catches++; if (method) of.push(`${(oatdata + method).toString(16)} ${(oatdata + o).toString(16)}`); }
    header = /(TRAMPOLINE|BRIDGE) OFFSET:$/.test(line);
    if (o) starts.add((oatdata + o).toString(16));
  }
  const file = path.join(cache, codeHash(image) + '.offsets');
  const had = fs.existsSync(file) ? fs.readFileSync(file, 'utf8').split('\n').filter(Boolean) : [];
  const all = new Set([...had, ...starts]);
  if (starts.size) fs.writeFileSync(file, [...all].join('\n') + '\n');
  // each catch block with its method's start (tools/android/page-lift.mjs lifts a method's catch blocks with it)
  if (of.length) fs.writeFileSync(file.replace(/\.offsets$/, '.catches'), of.join('\n') + '\n');
  console.log(`${path.basename(oat)}: ${starts.size} starts (${catches} catch blocks); ${path.basename(file)} had ${had.length}, now ${all.size}`);
}
