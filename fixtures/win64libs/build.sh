#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win64libs/build.sh [out dir, default out/win64libs]: 64-bit Windows programs that call a library of
# base/windows-x64 a recipe asks for (tests/run.sh win64libs): galaxy.exe, GOG Galaxy's SDK, and tobii.exe, Tobii's
# Stream Engine; each with its recipe (recipe.toml, tobii/recipe.toml). No C runtime of their own (msvcrt.dll's sprintf).
# The import libraries are made here from galaxy64.def (the SDK's C++ names) and stream_engine.def.
# Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/win64libs}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/galaxy64.def" -l "$out/libgalaxy64.a"
"$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/stream_engine.def" -l "$out/libstream_engine.a"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/galaxy.c" -o "$out/galaxy.exe" -L"$out" -lgalaxy64 -lkernel32 -lmsvcrt-os
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/tobii.c" -o "$out/tobii.exe" -L"$out" -lstream_engine -lkernel32 -lmsvcrt-os
echo "$out/galaxy.exe $out/tobii.exe"
