# React Native apps (2026-12-05)

A React Native app is mostly JavaScript. Its Android build ships that JavaScript compiled by Hermes into bytecode
(`assets/index.android.bundle` in the APK) and runs it on Hermes, with React Native's native side under it: the
Fabric renderer, the native modules, the views. `base/react-native:1` runs the same bundle on Hermes built for
WebAssembly, with a native side written for PISCO. Nothing of the app is lifted, and no Android runs under it.

**Status: experimental.** The first app is the Expo counter (`fixtures/expo-counter`, ours): a number and a button
that adds one to it. It starts, draws, and counts taps, in Node and in Chrome. What it measured is in
[Measured](#measured). The platform's contract is [spec/platforms/react-native.md](spec/platforms/react-native.md).

## Why not the Android runtime

PISCO can run an Android app on its lifted Linux with ART ([android.md](android.md)), and a React Native app is an
Android app. But that way a counter costs what any Android app costs: a kernel, ART, the framework's libraries and
Skia lifted, 40 s or more to its first frame, and its first lift about 90 minutes on a 4-core machine. The app's own
code is a 1.5 MB bundle that a JavaScript engine runs. Running that bundle on Hermes in WebAssembly skips everything
else, and Hermes is the engine it was compiled for, so it runs as it does on a phone.

What it costs: React Native's native side is ours, so an app works only as far as that side has what it asks for
([What it has](#what-it-has)). An app with native code of its own (a native module in Kotlin or C++) does not run
this way; the Android runtime is for those.

## How it works

The module (`app.wasm`) is the same for every app of the base:

- **Hermes 1.0.0's VM** (`hermesvmlean_a`: it runs bytecode, it has no compiler) and JSI, built for
  wasm32-wasip1-threads from Meta's release by `tools/hermes/build.sh` (`tools/setup-toolchain.sh hermes`). The
  patch (`tools/hermes/wasi.patch`) does for WASI what Hermes does for Emscripten, leaves out llvh's processes and
  signals, and makes Hermes's fast double-to-integer conversions WebAssembly's saturating ones (with a C cast, LLVM
  took `-1 >>> 0` to be 0, and every colour was transparent). JSI throws C++ exceptions: they are WebAssembly's
  (`-fwasm-exceptions`, wasi-sdk's libc++ built for them, and its libunwind).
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
tools/setup-toolchain.sh hermes                    # Hermes, JSI, Yoga: about 30 minutes, once
tools/build-expo-counter.sh                        # npm ci and expo export: out/expo-counter/root
target/release/pisco build recipes/expo-counter
target/release/pisco open expo-counter              # or: pisco run, with SW_INPUT for taps in Node
tests/run.sh expocounter
```

## What it has

The counter's components: `View` (background, border, radius, opacity), `Text` (size, weight, colour, alignment,
line height; one style per text), `Pressable`. Layout is all of Yoga's. Not yet: images, `ScrollView` and scrolling,
`TextInput` and the keyboard, fonts other than Liberation Sans, nested text styles, transforms, shadows, animations
driven natively, sound, the network (`fetch` is there and fails). A TurboModule the runtime does not have is logged
once (`TurboModule not provided: ...`) and is null to the app, as on a build without that module.

## Measured
