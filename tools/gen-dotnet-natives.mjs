// SPDX-License-Identifier: GPL-2.0-or-later
// Writes rt/dotnet/natives.gen.h from the NATIVE(library, result, name, (arguments)) lines of rt/dotnet/*.c (rt/dotnet/
// dotnet.h): the libraries a DllImport is looked up in, and one thunk for each shape of call, by which Mono's
// interpreter calls a C function. A shape is Mono's own string for it: the result's letter, then the arguments'
// (V none, I 32 bits, L 64, F float, D double).
//   node tools/gen-dotnet-natives.mjs [--check]
import fs from 'node:fs';
import path from 'node:path';
import { fileURLToPath } from 'node:url';
const dir = path.join(path.dirname(fileURLToPath(import.meta.url)), '../rt/dotnet'), out = path.join(dir, 'natives.gen.h');
// shapes of Mono's own C functions, which its libraries call the same way (QCalls)
const EXTRA = ['V', 'VI', 'VII', 'VIII', 'VIIII', 'VIIIII', 'I', 'II', 'III', 'IIII', 'IIIII', 'IIIIII', 'IIIIIII', 'IIIIIIII', 'L', 'LI', 'VL', 'VIL', 'ILI', 'IIL', 'D', 'DD', 'DDD', 'DDDD', 'DDI', 'FF', 'FFF', 'FFFF', 'FFI', 'LL', 'LLL', 'LIL', 'LII', 'LIII', 'LILL', 'IL', 'ILL', 'IIIL', 'IILI', 'IIIIL', 'VLI', 'VIIL', 'VILI', 'VIIIIIIII', 'VIIIIII', 'VIIIIIII', 'IIIIIIIII', 'IIIIIIIIII', 'DI', 'FI', 'ID', 'IF', 'LD', 'VID', 'VIF'];
const letter = (t) => { t = t.trim(); if (t === 'void') return 'V'; if (t.includes('*')) return 'I'; const w = t.split(/\s+/); return w.includes('float') ? 'F' : w.includes('double') ? 'D' : w.includes('s64') || w.includes('u64') ? 'L' : 'I'; };
const libs = new Map(), shapes = new Set(EXTRA);
for (const f of fs.readdirSync(dir).filter((n) => n.endsWith('.c')).sort()) {
  for (const line of fs.readFileSync(path.join(dir, f), 'utf8').split('\n')) {
    const m = line.match(/^NATIVE\(([^,]+), ([^,]+), (\w+), \((.*?)\)\) \{/); if (!m) { if (line.startsWith('NATIVE(')) throw new Error(`${f}: not read: ${line.slice(0, 100)}`); continue; }
    const [, named, ret, name, args] = m, lib = named === 'OPENSSL' ? 'libSystem.Security.Cryptography.Native.OpenSsl' : named, types = args === 'void' ? [] : args.split(',');
    const shape = letter(ret) + types.map((a) => letter(a.includes('*') ? a : a.replace(/\w+\s*$/, ''))).join('');
    shapes.add(shape); if (!libs.has(lib)) libs.set(lib, []); libs.get(lib).push({ name, shape });
  }
}
const C = { V: 'void', I: 'int', L: 's64', F: 'float', D: 'double' };
let t = '// SPDX-License-'+'Identifier: GPL-2.0-or-later\n// written by tools/gen-dotnet-natives.mjs from the NATIVE lines of rt/dotnet/*.c\n';
for (const s of [...shapes].sort()) {
  let i = 0, f = 0; const args = [...s.slice(1)].map((k) => (k === 'I' ? `ARG_I(${i++})` : k === 'L' ? `ARG_L(${(i += 2) - 2})` : `ARG_${k}(${f++})`));
  const call = `((${C[s[0]]} (*)(${[...s.slice(1)].map((k) => C[k]).join(', ') || 'void'}))fn)(${args.join(', ')})`;
  t += `static void thunk_${s}(void *fn, MonoInterpMethodArguments *a) { ${s === 'V' ? '(void)a; ' : ''}${s[0] === 'V' ? '' : `RESULT(${C[s[0]]}) = `}${call}; }\n`;
}
t += `static const struct { const char *shape; void *thunk; } native_thunks[] = {\n${[...shapes].sort().map((s) => `  {"${s}", thunk_${s}},\n`).join('')}};\n`;
t += 'typedef struct { const char *name; void *fn; } NativeFunction;\ntypedef struct { const char *name; const NativeFunction *functions; } NativeLibrary;\n';
const id = (l) => l.replace(/\W/g, '_');
for (const [l, fns] of libs) {
  t += fns.map((f) => `extern void ${f.name}();\n`).join('');
  t += `static const NativeFunction functions_${id(l)}[] = {\n${fns.map((f) => `  {"${f.name}", ${f.name}},\n`).join('')}  {0, 0},\n};\n`;
}
t += `static const NativeLibrary native_libraries[] = {\n${[...libs.keys()].map((l) => `  {"${l}", functions_${id(l)}},\n`).join('')}};\n`;
if (process.argv.includes('--check')) { if (fs.readFileSync(out, 'utf8') !== t) { console.error('rt/dotnet/natives.gen.h is not what tools/gen-dotnet-natives.mjs writes'); process.exit(1); } }
else fs.writeFileSync(out, t);
