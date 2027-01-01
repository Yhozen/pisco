#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// tests/dxil-wasm.mjs [folder of containers]: the page's tools for Direct3D 12 shaders (web/gpu/dxil-wasm.js, built by
// tools/build-dxil-wasm.sh) say what the native host's say, byte for byte: each container translated by both. And what is no
// shader is refused with words, and the next one translated all the same. Skipped where either is not built.
import fs from 'node:fs'; import path from 'node:path'; import { translateDxil } from '../web/gpu/dxil-translate.js'; import { dxilTools } from '../web/gpu/dxil-wasm.js'; import { leave } from '../web/leave.mjs';
const root = path.resolve(import.meta.dirname, '..'), at = path.join(root, 'web/dxil'), from = process.argv[2] ?? process.env.DXIL_CONTAINERS;
if (!fs.existsSync(path.join(at, 'naga.wasm'))) { console.log('skip dxil-wasm: no web/dxil (tools/build-dxil-wasm.sh)'); leave(0); }
const module = (n) => new WebAssembly.Module(fs.readFileSync(path.join(at, `${n}.wasm`))), page = dxilTools({ naga: module('naga'), dxil: module('dxil-spirv') });
let bad = 0; const fails = async (what, f, says) => { try { await f(); bad++; console.log(`FAIL ${what}: no error`); } catch (e) { if (!says.test(e.message)) { bad++; console.log(`FAIL ${what}: ${e.message}`); } } };
await fails('no container', () => page.spirv(new Uint8Array(64)), /dxil-spirv: /); await fails('no SPIR-V', () => page.wgsl(new Uint8Array(20)), /naga: /); await fails('no WGSL', () => page.check('fn main( {'), /naga: /);
await page.check('@compute @workgroup_size(1) fn main() {}');
let n = 0; if (from) {
  let native = null; try { native = (await import('../web/gpu/native.mjs')).install().tools; } catch (e) { console.log(`skip dxil-wasm: no native add-on (${e.message})`); leave(bad ? 1 : 0); }
  const one = async (tools, b, size, pair) => { try { const r = await translateDxil(b.slice(0, size), pair ? b.slice(size) : undefined, tools); return JSON.stringify([r.code, r.info]); } catch (e) { return `error: ${e.message}`; } };
  for (const f of fs.readdirSync(from).filter((x) => x.endsWith('.dxbc')).sort()) {
    const b = new Uint8Array(fs.readFileSync(path.join(from, f))), size = new DataView(b.buffer).getUint32(24, true), [x, y] = [await one(page, b, size, f.includes('+')), await one(native, b, size, f.includes('+'))]; n++;
    if (x !== y) { bad++; if (bad < 10) { let i = 0; while (x[i] === y[i]) i++; console.log(`FAIL ${f}: ${x.slice(Math.max(0, i - 60), i + 60)} | ${y.slice(Math.max(0, i - 60), i + 60)}`); } }
  }
}
console.log(`${bad ? 'FAIL' : 'PASS'} dxil-wasm: ${n} containers as the native host translates them${bad ? `, ${bad} wrong` : ''}`); leave(bad ? 1 : 0);
