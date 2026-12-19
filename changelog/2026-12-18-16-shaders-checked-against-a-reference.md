---
title: Direct3D 11 shaders checked against a reference
---
The DXBC translator (`web/gpu/dxbc2wgsl.js`) is now checked for what its WGSL computes, not only for WGSL that
compiles. `tools/dxbc-wgsl/dxbc-ref.mjs` interprets the bytecode as the Direct3D 11 specification says, with how far a
GPU may be from each value; `tools/dxbc-wgsl/diffcheck.mjs` runs each translation in headless Chrome on random inputs
and compares every output. The contract is a page of its own: `docs/spec/shaders.md`.

- **Translated now**: inputs and outputs addressed by a register (`dcl_indexRange`), and `SV_ClipDistance` as
  WebGPU's `clip_distances` (the page asks for `clip-distances`; without it the distances are dropped, as before).
  A pixel shader that reads a clip distance links. `SV_CullDistance` is still dropped: WebGPU has none.
- **Fixed by the check**: `movc` and `swapc` with a negated source, `sincos`, `imul` and `umul` whose destination
  is their source, `resinfo` past the last level, `ld` on a 1D texture, a 1D texture's offset, `sample_l`'s level on
  a depth texture, `ibfe` of width 0 on Metal, and literals that WGSL refused to compute while compiling (1/0, the
  root of a negative). `min`, `max`, `saturate`, `ftoi` and `ftou` of a NaN are now Direct3D's.
- **BioShock Remastered**: its 18,460 different shaders (`ShaderCache.pcs11`) all translate (2.3 s in Node), naga
  validates all of them, and on an Apple GPU 17,834 agree with the reference on every value; the other 626 differ
  only after a NaN, an infinity, a denormal or a value near the float range, none otherwise.
- `tests/run.sh dxbcdiff` (a default step): 8 shaders written by hand and 300 random ones, on SwiftShader.
  `tests/run.sh dxbcgame` does the same with a game's own shaders (`DXBC_GAME`), on the machine's GPU.
- **Found on the way**, Chrome on an Apple GPU: a texel offset is ignored when the sampler repeats or mirrors;
  `0xfffffffcu / b` is wrong for constants from `0xfffffff0` up; a signed `extractBits` of count 0 is not 0; float
  products are reordered (`(0 * x) * 3e38` gives a NaN). The spec page lists them.
- **What 18,460 shaders cost a page** (measured, nothing changed yet): translating is not it (0.11 ms a shader);
  a pipeline is: 147 ms each made one after the other on Metal, 20 ms each when 2,000 are asked for at once, and a
  draw waits for its pipeline. The pull request has the numbers and the next step.
