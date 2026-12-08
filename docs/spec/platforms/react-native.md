# React Native apps (`react-native`)

**Experimental. This page may change without a new schema.** A builder must say, when it builds an app of this base,
that the base is experimental.

`base/react-native:1` runs a React Native app from its JavaScript as its Android build ships it: the bundle in an
APK's `assets/`, compiled to Hermes's bytecode. Nothing of the app is machine code and nothing is lifted. The module
is the base's runtime, the same for every app of the base: Hermes's VM, React Native's native side (`rt/react-native`),
Yoga for layout. [docs/react-native.md](../../react-native.md) says how it works and what it does not do yet.

## The recipe

The app's files are an APK's `assets/` folder, or what `expo export --platform android` writes, laid out the same:

| File | Is |
|---|---|
| `assets/index.android.bundle` | the app's JavaScript as Hermes bytecode, version 99 (React Native 0.88, Hermes 1.0.0). A builder must refuse another version, or plain JavaScript |
| `assets/app.config` | Expo's public config (JSON), when the app uses Expo; `expo-constants` reads it |

`[run]` has `exe`, the bundle, and nothing else: no arguments, no display (the window is the host's).

```toml
[[extract]]
kind = "folder"
input = "root"
app = "/"

[run]
exe = "/assets/index.android.bundle"
```

## The image

`architecture` is `wasm` and `os` is `react-native`. `guest` is null, `imports` is empty, `cpu.features` is empty.
The module is `app.wasm`, as for every base; a host runs it with the app's folder the bundle's (`assets/`).

## Running

The window is 720 by 1280 pixels at 320 dpi (360 by 640 dp) unless `SW_SCREEN=<w>x<h>@<dpi>` says otherwise. The
frames are RGBA textures on the GPU ring, as the Android runtime's. Touches come through the same input ring as
`android-x64`'s (`android_input_open`): a pointer on the page's canvas, `tap X Y` lines of `SW_INPUT` in Node, in
the frame's pixels.

## Not in the specification

Which of React Native's components and native modules the runtime has: that is the runtime's, and grows
([docs/react-native.md](../../react-native.md#what-it-has)).
