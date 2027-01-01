# Spike: GTA IV (Steam, Complete Edition) in pisco, 2027-01-01

Research only. Nothing here is for merging. No game file, and nothing translated from one, is in this branch.

## Rule kept

The protection runs as shipped. No decrypted code is saved or printed, nothing is patched, and nothing answers in
Steam's or Rockstar's place. Where the game says it needs the Rockstar Games Launcher, the spike stops.

## How far it gets (Node, WSL)

1. `GTAIV.exe` translates (52 MB of wasm). Only the first 1 MiB of its 10.4 MiB `.text` is encrypted on disk.
2. Rockstar's entry stub (`.rkstr`) runs. It needs `PEB->Ldr` (`SW_PEB_LDR=1`).
3. It loads `MTLX.dll`, whose code is packed and obfuscated. Run-time translation (`LATE=1`) handles the packing and
   then recurses without end: the flow does not follow calls and returns. An interpreter (`INTERP=<tiny386>`,
   `SW_INTERP=MTLX.dll`) runs it: 333,598,509 instructions in about 4 s, and `LoadLibrary` succeeds.
4. The stub jumps to the game's entry point (given to the lifter as `--entry df922b`).
5. `MTLX` lists processes and modules, reads
   `HKLM\SOFTWARE\WOW6432Node\Rockstar Games\Launcher` `InstallFolder`, finds nothing, shows
   "The Rockstar Games Launcher is required to play this title" and ends the process.

The first MiB is still encrypted at that point.

## Reproduce

    cp <GTAIV>/MTLX.dll ~/scratch/gta-iv-run/          # and GTAIV.exe
    git clone https://github.com/hchunhui/tiny386 ~/scratch/third/tiny386     # BSD-3-Clause; 10003c3
    OPT="-O1 -fno-vectorize -fno-slp-vectorize" LIFT_ARGS="--entry df922b" LOAD="$D/MTLX.dll=MTLX.dll" \
      INTERP=~/scratch/third/tiny386 LATE=1 tools/build-app.sh $D/GTAIV.exe $D/out
    SW_INTERP=MTLX.dll SW_PEB_LDR=1 SW_ROOT=<GTAIV> SW_STRICT=1 node web/run-node.mjs $D/out/app.wasm <GTAIV>/GTAIV.exe

The OPT flags get past a clang wasm backend crash (`Cannot select: CONVERT_LOW_S`).

## What it says about pisco

- Translating ahead of time, translating at run time and interpreting can share one memory and one import table.
- Run-time translation alone is not enough for obfuscated code; an interpreter is.
- Still to design: the encrypted MiB must not be translated ahead of time (what is there at build time is not code),
  and must be translated or interpreted after `MTLX` has decrypted it.
- The prototype's limits: one thread, Node only, 32-bit; the interpreter's x87 is in doubles, and its FPU and SSE
  state is not shared with translated code.

## Not shown

- That the game runs past the launcher check. It has not.
- Graphics, sound, input for this game. pisco's Direct3D 9 is untested with it.
- Any run in a browser.

## Others' work looked at

- LibertyFlux (same binary, by checksum): the stub calls `MTLX`, which changes the first page of code.
- gtav-recomp: Xbox 360; finds missed entries with a manifest derived by running. Useful method.
- gta4-web, LibertyRecomp, Grand-V: Xbox 360 or unclear origin, ship keys or game-derived files. Not used.
- reVC and its web ports: taken down before; their licence also tells AI agents to open a pull request. Not used.
