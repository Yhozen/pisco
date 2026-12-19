#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/seh32/build.sh [out dir, default out/seh32] [C runtime DLL's name, default msvcrt.dll]: seh.exe (C: the
# fs:[0] chain, __try, setjmp) and eh.exe (C++ exceptions with the MSVC ABI), 32-bit, built by clang for
# i686-pc-windows-msvc and lld-link with import libraries made from lib/*.def: no Windows SDK and no Microsoft file.
# The C runtime DLL they import from is the second argument: msvcrt.dll (the runtime's own) or msvcr110.dll
# (Microsoft's, lifted beside them; then std::exception is the DLL's, and eh.exe also imports two functions that
# throw from the C++ library DLL of the same number, msvcp110.dll). Environment: MINGW (llvm-mingw's folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/seh32}; crt=${2:-msvcrt.dll}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; B=$MINGW/bin
t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
def=""; [ "$crt" = msvcrt.dll ] || def="-DCRT_EXCEPTION"
{ echo "LIBRARY $crt"; cat "$here/lib/crt.def"; [ -z "$def" ] || grep -v EXPORTS "$here/lib/exception.def"; } > "$t/crt.def"
"$B/llvm-dlltool" -m i386 -k -d "$here/lib/kernel32.def" -l "$t/kernel32.lib"
"$B/llvm-dlltool" -m i386 -k -d "$t/crt.def" -l "$t/crt.lib"
cxx=""; if [ -n "$def" ]; then { echo "LIBRARY ${crt/msvcr/msvcp}"; cat "$here/lib/cxx.def"; } > "$t/cxx.def"; "$B/llvm-dlltool" -m i386 -k -d "$t/cxx.def" -l "$t/cxx.lib"; cxx=$t/cxx.lib; fi
cc=("$B/clang" --target=i686-pc-windows-msvc -O1 -fms-extensions -ffreestanding -fno-builtin -fno-stack-protector -Wall -Wextra $def -c)
"${cc[@]}" "$here/seh.c" -o "$t/seh.obj"
"${cc[@]}" -fexceptions -fcxx-exceptions "$here/eh.cpp" -o "$t/eh.obj"
"${cc[@]}" -fexceptions -fcxx-exceptions "$here/support.cpp" -o "$t/support.obj"
link=("$B/lld-link" /nologo /entry:start /subsystem:console /nodefaultlib /safeseh:no /fixed:no)
"${link[@]}" "/out:$out/seh.exe" "$t/seh.obj" "$t/kernel32.lib" "$t/crt.lib"
"${link[@]}" "/out:$out/eh.exe" "$t/eh.obj" "$t/support.obj" "$t/kernel32.lib" "$t/crt.lib" $cxx
echo "$out/seh.exe $out/eh.exe"
