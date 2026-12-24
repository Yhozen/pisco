#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win64libs/build.sh [out dir, default out/win64libs]: 64-bit Windows programs that call a library of
# base/windows-x64 a recipe asks for (tests/run.sh win64libs): galaxy.exe, GOG Galaxy's SDK, tobii.exe, Tobii's
# Stream Engine and Game Integration API, xess.exe, Intel's XeSS, and geforce.exe, GeForce Experience's SDK; each with its
# recipe (recipe.toml, tobii/recipe.toml, ...). No C runtime of their own (msvcrt.dll's sprintf).
# The import libraries are made here from galaxy64.def (the SDK's C++ names) and the other .def files.
# Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/win64libs}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/galaxy64.def" -l "$out/libgalaxy64.a"
for l in stream_engine tobii_gameintegration xess geforce; do "$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/$l.def" -l "$out/lib$l.a"; done
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/galaxy.c" -o "$out/galaxy.exe" -L"$out" -lgalaxy64 -lkernel32 -lmsvcrt-os
for t in "tobii -lstream_engine -ltobii_gameintegration" "xess -lxess" "geforce -lgeforce"; do
  "$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
    "$here/${t%% *}.c" -o "$out/${t%% *}.exe" -L"$out" ${t#* } -lkernel32 -lmsvcrt-os
done
echo "$out/galaxy.exe $out/tobii.exe $out/xess.exe $out/geforce.exe"
