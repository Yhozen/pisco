---
title: "Rise of the Tomb Raider: the census"
---
A 64-bit Windows game of 2016 (Crystal Dynamics' engine, ported to the PC by Nixxes), from GOG's build, read in
place and not yet lifted (`docs/rise-of-the-tomb-raider.md`).

- **What it is made of**: an exe of 27.5 MB with FMOD Ex and Scaleform inside, Bink 2, Microsoft's C++ runtime of
  2019, GOG's stand-in for Steam's API over Galaxy's SDK 1.152, and NVIDIA's and Tobii's optional libraries. No
  wrapper and no copy protection.
- **What it asks of Windows**: 784 functions from 35 DLLs. Of the 601 that are not its own DLLs', the 64-bit base
  answers 421; most of the rest belong to the launcher's dialog, the crash reporter and devices it can do without.
- **The shaders**: 113,373 distinct DXBC programs in its archives and 900 in the exe, none DXIL. The translator
  takes all but the hull and domain shaders (tessellation), the exe's 66 geometry shaders and 342 that use `lod` (341 in the archives, 1 in the exe).
- **The plan**: Direct3D 11 rather than 12, wasm64 (the engine reserves 3 GiB at its start), six images lifted, and
  milestones to the first level, with the three problems most likely to stop it: tessellation and geometry
  shaders, the number of shaders and pipelines, and memory on a 16 GB Mac.
