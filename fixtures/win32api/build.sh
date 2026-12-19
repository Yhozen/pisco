#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win32api/build.sh [out dir, default out/win32api]: win32api.exe, a 32-bit Windows program with no C
# runtime of its own. Four import libraries are made here from .def files: Galaxy.dll's (the SDK's C++ names), and
# XINPUT1_3.dll's, COMCTL32.dll's and DSOUND.dll's with the functions a game imports by ordinal imported that way.
# Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/win32api}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
"$MINGW/bin/llvm-dlltool" -m i386 -d "$here/galaxy.def" -l "$out/libgalaxy.a"
"$MINGW/bin/llvm-dlltool" -m i386 -k -d "$here/xinput1_3.def" -l "$out/libxinput13.a"
"$MINGW/bin/llvm-dlltool" -m i386 -k -d "$here/comctl32.def" -l "$out/libcomctl.a"
"$MINGW/bin/llvm-dlltool" -m i386 -k -d "$here/dsound.def" -l "$out/libdsound8.a"
for laa in "" -laa; do   # the same program twice: as it is, and marked large-address-aware
  "$CC" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console ${laa:+-Wl,--large-address-aware} \
    "$here/win32api.c" -o "$out/win32api$laa.exe" -L"$out" -lgalaxy -lkernel32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lole32 \
    -lcomctl -lwinmm -lxinput13 -ldinput8 -ldsound8 -lucrtbase -lmsvcrt-os "$("$CC" -print-libgcc-file-name)"
done
echo "$out/win32api.exe"
