// SPDX-License-Identifier: GPL-2.0-or-later
// A machine's programs in modules of their own (tools/build-app.sh SIDE_PROGRAMS): wasm side modules (position-
// independent, the dylink.0 convention) loaded into the app's memory and function table, as a dynamic linker
// loads a library. The app's module gives them what they import (its functions, its data's addresses, its C stack
// pointer); each is then registered with the machine (rt/microvm-x64/run.c rt_program_register).
const leb = (b, at) => { let v = 0, s = 0, x; do { x = b[at.i++]; v |= (x & 0x7f) << s; s += 7; } while (x & 0x80); return v >>> 0; };
function dylink(module) {
  const sec = WebAssembly.Module.customSections(module, 'dylink.0')[0];
  if (!sec) throw new Error('not a side module (no dylink.0 section)');
  const b = new Uint8Array(sec), at = { i: 0 }, info = { memSize: 0, memAlign: 0, tableSize: 0 };
  while (at.i < b.length) {
    const kind = b[at.i++], len = leb(b, at), end = at.i + len;
    if (kind === 1) { info.memSize = leb(b, at); info.memAlign = leb(b, at); info.tableSize = leb(b, at); }
    at.i = end;
  }
  return info;
}
// What a lifted program is kept and found by (web/lift.mjs's cache, an image's config `lifted`): the bytes of its ELF
// image (as the machine took it from memory) that do not change while it runs, to hash: each loadable segment's
// place in the image (its address less the first's) and the segments that are not written (its code and constants).
// Not its writable data: the process has been writing it. Not where it is: the machine moves a program's lifted
// code to wherever its image is (rt/microvm-x64/run.c, the lifter's pic_delta).
export function imageKeyParts(image) {
  const dv = new DataView(image.buffer, image.byteOffset, image.byteLength), parts = [];
  const phoff = Number(dv.getBigUint64(32, true)), n = dv.getUint16(56, true); let first = null;
  for (let i = 0; i < n; i++) {
    const p = phoff + 56 * i;
    if (dv.getUint32(p, true) !== 1) continue;
    const va = dv.getBigUint64(p + 16, true); first ??= va;
    const rel = new Uint8Array(8); new DataView(rel.buffer).setBigUint64(0, va - first, true); parts.push(rel);
    // (not the ELF header and the program headers, in the first segment: the machine writes where the image is into them)
    if (!(dv.getUint32(p + 4, true) & 2)) { const off = Number(dv.getBigUint64(p + 8, true)), sz = Number(dv.getBigUint64(p + 32, true)), skip = off === 0 ? phoff + 56 * n : 0; parts.push(image.subarray(off + skip, off + sz)); }
  }
  return parts;
}
// bytes: the module's (or the module, compiled); main: the app's instance; memory: its memory. Returns the side module's instance.
export function loadSide(bytes, main, memory, name) {
  const module = bytes instanceof WebAssembly.Module ? bytes : new WebAssembly.Module(bytes), dl = dylink(module), ex = main.exports;
  const memBase = dl.memSize ? ex.rt_side_alloc(dl.memSize, 2 ** dl.memAlign) : 0;
  const table = ex.__indirect_function_table, tableBase = table.length;
  if (dl.tableSize) table.grow(dl.tableSize);
  const env = { memory, __indirect_function_table: table, __stack_pointer: ex.__stack_pointer,
    __memory_base: new WebAssembly.Global({ value: 'i32', mutable: false }, memBase), __table_base: new WebAssembly.Global({ value: 'i32', mutable: false }, tableBase) };
  const got = {}, gotFunc = {};
  for (const i of WebAssembly.Module.imports(module)) {
    if (i.module === 'env' && i.kind === 'function') { if (!ex[i.name]) throw new Error(`${name}: the app exports no ${i.name}`); env[i.name] = ex[i.name]; }
    else if (i.module === 'GOT.mem') { if (!ex[i.name]) throw new Error(`${name}: the app exports no ${i.name}`); got[i.name] = new WebAssembly.Global({ value: 'i32', mutable: true }, ex[i.name].value); }
    else if (i.module === 'GOT.func') { const at = table.length; table.grow(1); table.set(at, ex[i.name]); gotFunc[i.name] = new WebAssembly.Global({ value: 'i32', mutable: true }, at); }
  }
  const side = new WebAssembly.Instance(module, { env, 'GOT.mem': got, 'GOT.func': gotFunc });
  side.exports.__wasm_apply_data_relocs?.(); side.exports.__wasm_call_ctors?.();
  // (its program by its name, or the one it has: a module kept under another key than the one it was lifted as)
  const def = side.exports[`${name}_program`] ?? Object.entries(side.exports).find(([k]) => k.endsWith('_program'))?.[1];
  if (!def) throw new Error(`${name}: no ${name}_program`);
  const at = memBase + def.value;   // (a side module exports its data's addresses from its memory base)
  ex.rt_program_register(at);
  if (typeof process !== "undefined" && process.env?.SW_TRACE) console.error(`pisco: ${name}: a module of its own at 0x${memBase.toString(16)}, table from ${tableBase}, its program at 0x${at.toString(16)}`);
  return side;
}
