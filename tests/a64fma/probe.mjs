// SPDX-License-Identifier: GPL-2.0-or-later
// tests/a64fma/probe.mjs <probe.wasm>: whether this engine's relaxed multiply-add is fused here: (1+2^-23)^2 - (1+2^-22)
// is 2^-46 fused, 0 not. Prints fused, unfused or none (no relaxed SIMD: the module does not compile)
import { readFileSync } from 'fs';
try {
  const { instance: { exports: e } } = await WebAssembly.instantiate(readFileSync(process.argv[2]));
  const x = Math.fround(1 + 2 ** -23); console.log(e.probe(x, x, -Math.fround(1 + 2 ** -22)) === 2 ** -46 ? 'fused' : 'unfused');
} catch { console.log('none'); }
