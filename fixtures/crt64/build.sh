#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/crt64/build.sh [out dir, default out/crt64]: crt64.exe, a 64-bit Windows program whose C functions all come
# from msvcrt.dll and that has no C runtime of its own. The import library is made here from the names it uses (not
# MinGW's libmsvcrt-os.a, which puts wrappers of its own in front of some, exit among them). Environment: MINGW.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/crt64}; mkdir -p "$out"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; B=$MINGW/bin
printf 'LIBRARY msvcrt.dll\nEXPORTS\nprintf\nsprintf\n_snprintf\nfprintf\n__iob_func\nqsort\nstrcmp\nexit\n_errno\n_open\n_write\n_close\n_unlink\n_time64\n_stat64\n_fstat64\n' > "$out/msvcrt.def"
"$B/llvm-dlltool" -m i386:x86-64 -d "$out/msvcrt.def" -l "$out/msvcrt.lib"
printf 'LIBRARY kernel32.dll\nEXPORTS\nGetModuleHandleA\nGetProcAddress\n' > "$out/kernel32.def"
"$B/llvm-dlltool" -m i386:x86-64 -d "$out/kernel32.def" -l "$out/kernel32.lib"
"$B/clang" -target x86_64-pc-windows-msvc -O1 -fno-stack-protector -fno-builtin -c "$here/crt64.c" -o "$out/crt64.obj"
"$B/lld-link" /nodefaultlib /subsystem:console /entry:start /out:"$out/crt64.exe" "$out/crt64.obj" "$out/msvcrt.lib" "$out/kernel32.lib"
echo "$out/crt64.exe"
