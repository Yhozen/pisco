---
title: React Native, the Expo counter
---
A React Native app's Android build carries its JavaScript as Hermes bytecode (`index.android.bundle`). A new
experimental base, `base/react-native:1`, runs that bundle as it is on Hermes built for WebAssembly, with React
Native's native side written for PISCO. No Android and no lifting under it. The first app is an Expo counter of
ours: it starts, draws, and counts taps in Node and in Chrome, with the same frames in both
([docs/react-native.md](https://github.com/Yhozen/pisco/blob/main/docs/react-native.md)).

- **Hermes for WASI**: Meta's release, patched as Hermes is for Emscripten, built by `tools/setup-toolchain.sh
  hermes` with JSI and Yoga 3.2.1. C++ exceptions are WebAssembly's.
- **The native side** (`rt/react-native`): timers, the scheduler, the TurboModules a bundle asks for at start, and
  Fabric's UI manager in JavaScript; Yoga's layout, frames drawn on the CPU, and touches from the hosts' input ring.
- **Measured** on a 4-core machine: the first frame about 100 ms after the module starts in Node, and 0.6 to 0.7 s
  after the player starts in headless Chrome (1.0 MB of module and 0.7 MB of bundle, gzipped); a touch to its
  frame in 8 to 17 ms. The player starts 2 workers ahead for a React Native app's threads, not 32: they had put its
  first frame 0.45 s later.
- **`tests/run.sh expocounter`**: the counter at 0, then 1 and 2 after two taps, against its recorded frames in
  Node, and the same three frames in headless Chrome.
