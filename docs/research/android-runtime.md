---
date: 2026-12-04
status: research (AR0), done; superseded by a runtime that was itself removed (docs/folded.md#android-on-the-machine). The harness is in android-runtime/; nothing of it is in crates/, rt/ or web/
---

# An Android runtime: a spike

AR0 asked whether one third-party Android app could run with its Dalvik bytecode translated to C and wasm, its x86-64
libraries lifted, and no kernel or system image under it. The runtime that was built instead ran Android's own ART
and framework in one process on a lifted Linux, and was removed on 2026-12-21
([folded](../folded.md#android-on-the-machine)). The measurements, the design the
spike proposed and its rungs are [folded](../folded.md#android-runtime-spike-ar0).

The throwaway harness stays in `android-runtime/`; each script's header says how to run it. Outputs go under
`out/android-spike/` (git-ignored).

- `dex2c/`: the dex-to-C translator, its C runtime and a 50-class fixture. `build.sh` builds the fixture and compares
  its output in Node with the JVM's; `bench.sh` times it. It looks for R8 9.5.34 at
  `out/android-spike/dex2c/r8dl/r8-9.5.34.jar` unless `R8_JAR` says otherwise; nothing downloads it.
- `robolectric/run.sh <apk>`: an app's launcher activity under Robolectric, with the network cut.
- `census/`: what an app asks of the Android 13 boot classpath (`extract.sh`, then `census.py`).
- `native/prelink.py`: an Android x86-64 shared object as the lifter's ELF front door takes one, for a census of
  its code.
