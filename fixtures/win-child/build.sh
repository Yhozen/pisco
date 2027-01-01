#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/win-child/build.sh [out dir, default out/winchild]: parent.exe and "my child.exe", 32-bit Windows programs of
# our own (tests/run.sh winchild). Environment: MINGW (llvm-mingw folder).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/winchild}; mkdir -p "$out/work dir"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
cc() { "$MINGW/bin/i686-w64-mingw32-clang" -O1 -Wall -ffreestanding -fno-stack-protector -fno-builtin -nostdlib -Wl,--entry=_start -Wl,--subsystem,console "$1" -o "$2" -lkernel32; }
cc "$here/parent.c" "$out/parent.exe"
cc "$here/child.c" "$out/my child.exe"
cp "$out/my child.exe" "$out/no module.exe"
: > "$out/work dir/.keep"
