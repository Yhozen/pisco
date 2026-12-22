# React Native apps (2026-12-05)

A React Native app is mostly JavaScript. Its Android build ships that JavaScript compiled by Hermes into bytecode
(`assets/index.android.bundle` in the APK) and runs it on Hermes, with React Native's native side under it: the
Fabric renderer, the native modules, the views. `base/react-native:1` runs the same bundle on Hermes built for
WebAssembly, with a native side written for PISCO. Nothing of the app is lifted, and no Android runs under it.

**Status: experimental.** The first app is the Expo counter (`fixtures/expo-counter`, ours): a number and a button
that adds one to it. It starts, draws, and counts taps, in Node and in Chrome. What it measured is in
[Measured](#measured). The platform's contract is [spec/platforms/react-native.md](spec/platforms/react-native.md).

## Why not Android's own runtime

A React Native app is an Android app, and PISCO ran one Android app on its own ART and framework, on a lifted Linux
(removed since: [folded](folded.md#android-on-the-machine)). That way a counter costs what any Android app costs: a
kernel, ART, the framework's libraries and Skia lifted, 40 s or more to its first frame, and its first lift about 90
minutes on a 4-core machine. The app's own code is a 1.5 MB bundle that a JavaScript engine runs. Running that bundle
on Hermes in WebAssembly skips everything else, and Hermes is the engine it was compiled for, so it runs as it does
on a phone.

What it costs: React Native's native side is ours, so an app works only as far as that side has what it asks for
([What it has](#what-it-has)). An app with native code of its own (a native module in Kotlin or C++) does not run
this way; the Android runtime is for those.

## How it works

The module (`app.wasm`) is the same for every app of the base:

- **Hermes's VM** (`hermesvmlean_a`: it runs bytecode, it has no compiler; release `hermes-v260318099.0.5`, bytecode
  version 99, React Native 0.88's) and JSI, built for wasm32-wasip1-threads from Meta's release by
  `tools/hermes/build.sh` (`tools/setup-toolchain.sh hermes`). The patch (`tools/hermes/wasi.patch`) does for WASI
  what Hermes does for Emscripten, leaves out llvh's processes and signals, and makes Hermes's fast double-to-integer
  conversions WebAssembly's saturating ones (with a C cast, LLVM took `-1 >>> 0` to be 0, and every colour was
  transparent). JSI throws C++ exceptions: they are WebAssembly's
  (`-fwasm-exceptions`, wasi-sdk's libc++ built for them, and its libunwind), with the instructions of now
  (`try_table`, `-wasm-use-legacy-eh=false`) everywhere: Chrome refuses a module that mixes them with the legacy ones
  (`try`), which Node accepts.
- **`rt/react-native/env.js`**, compiled by `hermesc` into the module: what React Native's native side gives a
  bridgeless app, in JavaScript. Timers, `requestAnimationFrame`, the scheduler (`nativeRuntimeScheduler`), the
  TurboModules a bundle asks for at start (PlatformConstants, DeviceInfo, Appearance, the DOM module the responder
  walks parents with, and others; Expo's `ExponentConstants` from the app's `app.config`), and Fabric's UI manager:
  the shadow tree, committed by React, laid out and drawn after each commit. Touches become React Native's
  `topTouchStart`, `topTouchMove`, `topTouchEnd` on the view under the finger.
- **`rt/react-native/main.cpp`**: starts Hermes, gives env.js `__pisco` (the screen, the app's config, a log, the
  clock, Yoga's layout of a tree, drawing a list of rectangles, borders and texts), runs env.js and the bundle, then
  the loop: touches in, React's work, a frame when the tree changed, then a wait until a timer is due or a touch comes.
- **Yoga 3.2.1**, React Native's own layout, through its C API.
- **`rt/react-native/draw.c`**: the frame on the CPU, in RGBA: rounded rectangles and borders with antialiased edges,
  texts in Liberation Sans (stb_truetype), broken into lines at spaces. Bold is the regular face drawn twice.
- **`rt/react-native/host.c`**: the frame presented as a texture on the GPU ring (as the Android runtime's), touches
  from the hosts' input ring (as the Android runtime's), the app's files through `host_stat` and `host_read_file`.

`pisco build` of a React Native app checks that the bundle is Hermes bytecode of version 99, compiles the base's
sources and env.js once (cached like any runtime's), links them with Hermes, and writes the image: the base's layer,
the app's files, the module.

## Building and running the counter

```sh
tools/setup-toolchain.sh hermes                    # Hermes, JSI, Yoga: about 20 minutes, once
tools/build-expo-counter.sh                        # npm ci and expo export: out/expo-counter/root
target/release/pisco build recipes/expo-counter
target/release/pisco open out/images/expo-counter   # in the browser; or pisco run, with SW_INPUT's taps in Node
tests/run.sh expocounter
```

## What it has

The counter's components: `View` (background, border, radius, opacity), `Text` (size, weight, colour, alignment,
line height; one style per text), `Pressable`. Layout is all of Yoga's. Not yet: images, `ScrollView` and scrolling,
`TextInput` and the keyboard, fonts other than Liberation Sans, nested text styles, transforms, shadows, animations
driven natively, sound, the network (Expo's fetch module is an empty object: no request leaves). A TurboModule the runtime does not have is logged
once (`TurboModule not provided: ...`) and is null to the app, as on a build without that module.

## Measured

On one 4-core x86-64 machine (2026-12-05), the counter's image of `pisco build recipes/expo-counter`:

| What | Measured |
|---|---|
| the module (`app.wasm`) | 3.4 MB, 1.0 MB gzipped (2.0 MB of code); 7.2 MB with the DWARF that wasi-sdk's libc++ brings, now left out at the link |
| the bundle | 1.5 MB, 0.7 MB gzipped |
| in Node, `pisco run` to the first frame | 420 to 490 ms |
| in Node, the module's start to the first frame | 97 to 114 ms: Hermes, env.js and reading the bundle 37 to 57 ms, the bundle 17 to 22 ms, then React's first render, Yoga and the drawing |
| in headless Chrome (WebGPU on SwiftShader), the player's start to the first frame | 590 to 715 ms: the GPU's adapter 40 to 125 ms, the image fetched 200 to 300 ms (from `tools/serve.mjs` on the same machine), the module compiled 10 ms, the module's start to its first frame 140 to 240 ms |
| a touch to its frame | 8 to 9 ms in Node, 8 to 17 ms in Chrome |
| `tools/setup-toolchain.sh hermes` | 19 min 44 s |

The player had started 32 workers for an app's threads before the app's own, as it does for every app; on 4 cores
they put the first frame at 1030 to 1070 ms. A React Native app starts no threads (Hermes without its concurrent
collector), so its image's pool is 2 workers (`web/image.mjs`). Starting the app's worker before the 32 was no better:
the pool then slowed the module (its first frame 650 ms after its start).

Played by hand on a real GPU (2026-12-06): in Chrome on an Apple silicon Mac (macOS 26.6), served from that Mac by
`tools/serve.mjs` as `tools/web-export.mjs` wrote it, the counter draws and counts clicks. Through a free tunnel
(localhost.run) it did not start: the tunnel slowed the bundle's 1.5 MB for about 4 minutes, the worker's synchronous
request for it failed, and the app ended with exit 123.

Not measured yet: a phone, and the counter against React Native on Android (no oracle: its frames are checked
against the ones first recorded, `recipes/expo-counter/traces/frames.txt`).
