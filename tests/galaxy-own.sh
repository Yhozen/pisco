#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/galaxy-own.sh [can]: GOG's own Galaxy64.dll (SDK 1.139.2, the owner's copy: GALAXY64, by its sha256), lifted as it is with
# fixtures/win64libs/galaxy_own.c, a program of our own that asks it what a game asks at its start. Strict in Node, it must start
# with no error, say that nobody is signed in, fail the sign-in (GALAXY_SERVICE_NOT_AVAILABLE), refuse what needs a user, and shut
# down: fixtures/win64libs/galaxy_own.txt. The sign-in fails only after 22 tries to
# reach the client on this computer: about 15 seconds.
# `can`: why it cannot run, else nothing. Environment: MINGW, JOBS (compiles, default 2).
set -uo pipefail
cd "$(dirname "$0")/.."; dll=${GALAXY64:-$HOME/games/metro-exodus/Galaxy64.dll}; sha=1a0235adf0e8e780583de4fc9b3e54375ca1fcdc5b90f4f4f6faec710eaa6294
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
why() {
  [ -x "$MINGW/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw at MINGW=$MINGW"; return; }
  [ -f "$dll" ] || { echo "no Galaxy64.dll of the SDK 1.139.2 at GALAXY64=$dll"; return; }
  [ "$(sha256sum < "$dll" | cut -d' ' -f1)" = $sha ] || echo "GALAXY64=$dll is another version"
}
w=$(why); [ "${1:-}" = can ] && { echo "$w"; exit 0; }; [ -z "$w" ] || { echo "$w"; exit 1; }
d=out/galaxyown; rm -rf $d/in; mkdir -p $d/in; cp "$dll" $d/in/Galaxy64.dll
"$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d fixtures/win64libs/galaxy64.def -l $d/libgalaxy64.a && \
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  fixtures/win64libs/galaxy_own.c -o $d/in/galaxy_own.exe -L$d -lgalaxy64 -lkernel32 -lmsvcrt-os > $d/exe.log 2>&1 || { tail -5 $d/exe.log; echo "FAIL: galaxy_own.c did not compile"; exit 1; }
WIDTH=wasm64 BASE=windows-x64 SPLIT=48 JOBS=${JOBS:-2} tools/build-app.sh $d/in/galaxy_own.exe $d/app > $d/build.log 2>&1 || { tail -5 $d/build.log; echo "FAIL: did not build ($d/build.log)"; exit 1; }
SW_STRICT=1 timeout 120 node web/run-node.mjs $d/app/app.wasm $d/in/galaxy_own.exe > $d/out.txt 2> $d/log.txt || { tail -5 $d/log.txt; echo "FAIL: the program's exit status ($d/log.txt)"; exit 1; }
tr -d '\r' < $d/out.txt | diff - fixtures/win64libs/galaxy_own.txt || { echo "FAIL: not the expected answers (< ours, > expected)"; exit 1; }
echo "$(wc -l < fixtures/win64libs/galaxy_own.txt) answers of GOG's own DLL as expected"
