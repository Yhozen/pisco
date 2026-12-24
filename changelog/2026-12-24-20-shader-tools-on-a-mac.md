---
title: The shader compilers on a Mac
---
Programs that compile HLSL while they run (`D3DCompile`) have their shaders compiled when the image is built, with
Microsoft's dxc. Microsoft publishes it for Windows and Linux, not for macOS. `tools/setup-toolchain.sh dxc-macos` builds
the same release from its source, into `~/tools/dxc-macos`, and `tools/hlsl-prep.mjs` finds it there. The `dxil` step
(the DXIL translator) works on a Mac too: it looked for a Linux library's name, and for `nproc`.
