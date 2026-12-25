#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/unreal64/build.sh [out dir, default out/unreal64]: unreal64.exe, a 64-bit Windows program with no C runtime of
# its own that calls what an Unreal Engine 5 program asks of Windows up to its first frame. The C functions come from
# ucrtbase.dll by an import library made here from the names it uses, as an engine's program built by Visual C++ has them.
# The program is run with the name of a part (parts.h), each a file here. Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/unreal64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; B=$MINGW/bin
{ echo "LIBRARY ucrtbase.dll"; echo EXPORTS; cat "$here/ucrt.names"; } > "$out/ucrt.def"
"$B/llvm-dlltool" -m i386:x86-64 -d "$out/ucrt.def" -l "$out/ucrt.lib"
# (an engine's program imports oleaut32 by number, as Microsoft's import library has it)
printf 'LIBRARY OLEAUT32.dll\nEXPORTS\nGetErrorInfo @200 NONAME\n' > "$out/oleaut32.def"; "$B/llvm-dlltool" -m i386:x86-64 -d "$out/oleaut32.def" -l "$out/oleaut32.lib"
"$B/x86_64-w64-mingw32-windres" "$here/unreal64.rc" -O coff -o "$out/unreal64.res.o"
src=(); while read -r part; do src+=("$here/$part.c"); done < <(sed -n 's/^PART(\(.*\))$/\1/p' "$here/parts.h")
"$B/x86_64-w64-mingw32-clang" -O1 -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wno-incompatible-library-redeclaration -Wno-inconsistent-dllimport -DUNICODE -Wl,--entry=start -Wl,--subsystem,console \
  "$here/main.c" "${src[@]}" "$out/unreal64.res.o" "$out/ucrt.lib" "$out/oleaut32.lib" -o "$out/unreal64.exe" \
  -lkernel32 -luser32 -lgdi32 -ladvapi32 -lshell32 -lole32 -luuid -lsetupapi -lws2_32 -liphlpapi -lbcrypt -lcrypt32 -lwinhttp -limm32 -ldwmapi -luxtheme -lshlwapi -luiautomationcore
echo "$out/unreal64.exe"
