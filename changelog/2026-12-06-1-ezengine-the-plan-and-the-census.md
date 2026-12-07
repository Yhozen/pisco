---
title: ezEngine, the plan and the census
---
ezEngine 26.9's binary release becomes the reference workload for Direct3D 11 on the Windows x64 runtime, the step
before Skyrim Special Edition. Measured before any runtime code: MeshRenderSample is 4.7 million lifted
instructions and needs 211 Windows functions the runtime does not answer yet; Asteroids 5.7 million and 214;
Testing Chambers 11.1 million. Under Wine on llvmpipe the samples draw on Direct3D 11 from the release's 234
precompiled shaders.

- three recipes (`ez-mesh-render`, `ez-asteroids`, `ez-testing-chambers`) take the release zip from GitHub by its
  sha256 and Microsoft's C++ runtime from the user
- a zip step can take only some of the archive (`files`), so the editor and Qt are not lifted
- `pisco census` counts the plugins an app loads itself (`[code] load`)
- the plan: five lines of work (ezEngine, Direct3D 11, DXBC shaders, Memory64, WASAPI), in docs/ezengine.md
