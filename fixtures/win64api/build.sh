#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win64api/build.sh [out dir, default out/win64api]: win64api.exe, a 64-bit Windows program with no C runtime
# of its own and a version resource (win64api.rc). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/win64api}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
"$MINGW/bin/x86_64-w64-mingw32-windres" "$here/win64api.rc" -O coff -o "$out/win64api.res.o"
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=start -Wl,--subsystem,console \
  "$here/win64api.c" "$out/win64api.res.o" -o "$out/win64api.exe" -lbcrypt -lkernel32 -ladvapi32 -lversion -lntdll -lshell32 -ldbghelp -luser32 -lsetupapi -lwinmm -lshlwapi -lhid -lwininet -liphlpapi -ldxgi -lws2_32 -lwinhttp -ld3dcompiler_43 -lole32 -luuid -lmsvcrt-os
# the same program for 32 bits: what both bases answer with the same function (shared-32.txt)
"$MINGW/bin/i686-w64-mingw32-windres" "$here/win64api.rc" -O coff -o "$out/win64api-32.res.o"
"$MINGW/bin/i686-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console \
  "$here/win64api.c" "$out/win64api-32.res.o" -o "$out/win64api-32.exe" -lkernel32 -ladvapi32 -lversion -lntdll -lshell32 -ldbghelp -luser32 -lsetupapi -lwinmm -lshlwapi -lhid -lwininet -liphlpapi -ldxgi -lws2_32 -lwinhttp -ld3dcompiler_43 -lole32 -luuid -lmsvcrt-os \
  "$("$MINGW/bin/i686-w64-mingw32-clang" -print-libgcc-file-name)"
echo "$out/win64api.exe"
