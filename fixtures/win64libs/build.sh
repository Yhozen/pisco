#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win64libs/build.sh [out dir, default out/win64libs]: 64-bit Windows programs that call a library of
# base/windows-x64 a recipe asks for (tests/run.sh win64libs): galaxy.exe, GOG Galaxy's SDK, galaxy_sdk.exe, two versions of it, tobii.exe, Tobii's
# Stream Engine and Game Integration API, xess.exe, Intel's XeSS, and geforce.exe, GeForce Experience's SDK; each with its
# recipe (recipe.toml, tobii/recipe.toml, ...). No C runtime of their own (msvcrt.dll's sprintf).
# The import libraries are made here from galaxy64.def (the SDK's C++ names) and the other .def files.
# galaxy_sdk.exe goes in a folder of its own, galaxy_sdk/, with sdk/<version>/Galaxy64.dll: files of ours with that version
# in their resource and no function; 1.150's is beside the exe too.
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
sdk=$out/galaxy_sdk; mkdir -p "$sdk"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/galaxy_sdk.c" -o "$sdk/galaxy_sdk.exe" -lkernel32 -lmsvcrt-os
for v in 1.150 1.151 1.152.10; do
  mkdir -p "$sdk/sdk/$v"; n=$v.0.0.0; n=$(cut -d. -f1-4 <<<"$n" | tr . ,)
  "$MINGW/bin/x86_64-w64-mingw32-windres" -DSDK_VERSION="$n" "$here/galaxy_sdk.rc" -O coff -o "$sdk/$v.res.o"
  echo 'int entry(void) { return 1; }' | "$MINGW/bin/x86_64-w64-mingw32-clang" -shared -nostdlib -Wl,--entry=entry -x c - -x none "$sdk/$v.res.o" -o "$sdk/sdk/$v/Galaxy64.dll"
  rm "$sdk/$v.res.o"
done
cp "$sdk/sdk/1.150/Galaxy64.dll" "$sdk/Galaxy64.dll"
echo "$out/galaxy.exe $out/tobii.exe $out/xess.exe $out/geforce.exe $sdk/galaxy_sdk.exe"
