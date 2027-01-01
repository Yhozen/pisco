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
4. `MTLX` lists processes and modules, reads
   `HKLM\SOFTWARE\WOW6432Node\Rockstar Games\Launcher` `InstallFolder`, finds nothing, shows
   "The Rockstar Games Launcher is required to play this title" and ends the process.

The first MiB is still encrypted then, and the game's entry point has not been reached. The stub's jump to it
(`0xdf922b`) was seen only in a run without `MTLX`, where the stub skipped it; that run crashed in the encrypted MiB.

## The interpreter, measured

On our own library (`fixtures/interp`), a 30-million-round loop: native Windows 78 ms, translated 70 ms,
interpreted 4,531 ms (about 65 times slower; about 110 million instructions a second). A function whose flow does
not follow calls and returns gives 705082704 natively and interpreted, and **100000 translated, with no error**.

`SW_INTERP_ANY=1` interprets whatever has no translated function. It ran `fixtures/late-lift` with no compiler at
run time (7,224 instructions interpreted), in Node and in headless Chrome (`tools/run-chrome.mjs`). The loop in
Chrome: translated 69 ms, interpreted 4,201 ms.

## Encrypted code inside `.text`

`LIFTER_SKIP=auto` leaves out what is random on disk; in `GTAIV.exe` that is `0x401000..0x4fb000`, and the
instructions the lifter cannot lift fall from 3,835 to 7. A call into the range is the runtime's. On
`fixtures/encrypted-text` with a 30-million-round loop: native 16 ms, translated at run time 27 ms (and 180 ms once),
interpreted 1,737 ms. So: interpret only the obfuscated protection; translate decrypted code once it is there.

## The launcher

`Launcher.exe` (28 MB, 64-bit) has both code sections encrypted on disk (entropy 7.99). It translates from its
exception tables with 10.8% of instructions unknown, and stops at its first address. Beside it are a Windows
service, a Steam helper and a Chromium runtime of about 400 MB, and it needs an online sign-in. Not pursued.

## Reproduce

    cp <GTAIV>/MTLX.dll ~/scratch/gta-iv-run/          # and GTAIV.exe
    git clone https://github.com/hchunhui/tiny386 ~/scratch/third/tiny386     # BSD-3-Clause; 10003c3
    OPT="-O1 -fno-vectorize -fno-slp-vectorize" LIFT_ARGS="--entry df922b" LOAD="$D/MTLX.dll=MTLX.dll" \
      INTERP=~/scratch/third/tiny386 LATE=1 tools/build-app.sh $D/GTAIV.exe $D/out      # the --entry is only needed without MTLX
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
