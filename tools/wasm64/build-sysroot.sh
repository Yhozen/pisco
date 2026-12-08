#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/wasm64/build-sysroot.sh <wasi-libc.tar.gz> <llvm-project.src.tar.xz> <out folder>: a C library and compiler-rt's
# builtins for wasm64-wasip1-threads, which wasi-sdk 34 does not ship (docs/memory.md). wasi-libc (wasi-sdk 34's commit),
# ported by tools/wasm64/port-wasi-libc.py, and compiler-rt's builtins of the same LLVM as wasi-sdk's clang, both
# compiled by wasi-sdk's clang. <out>/sysroot is the --sysroot, <out>/resource the -resource-dir (clang's headers and
# the builtins) of a wasm64 build (tools/build-app.sh WIDTH=wasm64). tools/setup-toolchain.sh wasm64 fetches the two
# archives by packaging/toolchain.lock. Needs cmake 3.26 or later and ninja: when the machine's are older or missing,
# they are installed from PyPI into <out>/.venv. Two compiles at a time (JOBS).
set -euo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); libc_tar=$(realpath "$1"); llvm_tar=$(realpath "$2"); out=$3
case "$(uname -s)-$(uname -m)" in Darwin-arm64) WASI_HOST=arm64-macos ;; Darwin-*) WASI_HOST=x86_64-macos ;; *-aarch64) WASI_HOST=arm64-linux ;; *) WASI_HOST=x86_64-linux ;; esac
W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$WASI_HOST}; JOBS=${JOBS:-2}
mkdir -p "$out"; out=$(cd "$out" && pwd); tmp=$(mktemp -d "$out/.build.XXXXXX"); trap 'rm -rf "$tmp"' EXIT
# cmake and ninja
new_enough() { command -v ninja > /dev/null && command -v cmake > /dev/null && [ "$(printf '3.26\n%s\n' "$(cmake --version | awk 'NR == 1 {print $3}')" | sort -V | head -1)" = 3.26 ]; }
if ! new_enough; then
  [ -x "$out/.venv/bin/cmake" ] || { python3 -m venv "$out/.venv"; "$out/.venv/bin/pip" install -q cmake==4.5.1 ninja==1.13.2; }
  export PATH=$out/.venv/bin:$PATH
fi
# compiler-rt's builtins: every one that compiles for wasm (the x87's and the like do not), as wasi-sdk's own
# (GNU tar matches a member by pattern only with --wildcards; macOS's bsdtar does so always, and has no such option)
wild=; tar --version 2> /dev/null | grep -q GNU && wild=--wildcards
tar -xJf "$llvm_tar" -C "$tmp" $wild '*/compiler-rt/lib/builtins/*'
B=$(echo "$tmp"/llvm-project-*/compiler-rt/lib/builtins); mkdir -p "$tmp/rt"
# (the file is the command's last argument: macOS's xargs refuses a long command with -I)
ls "$B"/*.c | xargs -P "$JOBS" -n 1 sh -c 'n=$(basename "$3" .c); "$0/bin/clang" --target=wasm64-wasip1-threads -O2 -matomics -mbulk-memory -ffreestanding -fno-builtin -I"$1" -c "$3" -o "$2/rt/$n.o" 2> /dev/null || true' "$W" "$B" "$tmp"
for need in multi3 udivti3 addtf3 multf3 extenddftf2 trunctfdf2 fixtfsi floatsitf comparetf2; do [ -f "$tmp/rt/$need.o" ] || { echo "build-sysroot.sh: compiler-rt's $need did not compile" >&2; exit 1; }; done
rm -rf "$out/resource"; mkdir -p "$out/resource/lib/wasm64-unknown-wasip1-threads"
"$W/bin/llvm-ar" rcs "$out/resource/lib/wasm64-unknown-wasip1-threads/libclang_rt.builtins.a" "$tmp"/rt/*.o
ln -s "$W/lib/clang/$(ls "$W/lib/clang" | head -1)/include" "$out/resource/include"
# wasi-libc, ported
tar -xzf "$libc_tar" -C "$tmp"; L=$(echo "$tmp"/wasi-libc-*)
python3 "$root/tools/wasm64/port-wasi-libc.py" "$L"
cmake -S "$L" -B "$tmp/build" -G Ninja -DCMAKE_C_COMPILER="$W/bin/clang" -DCMAKE_AR="$W/bin/llvm-ar" -DCMAKE_NM="$W/bin/llvm-nm" \
  -DCMAKE_RANLIB="$W/bin/llvm-ranlib" -DTARGET_TRIPLE=wasm64-wasip1-threads -DBUILD_SHARED=OFF \
  -DBUILTINS_LIB="$out/resource/lib/wasm64-unknown-wasip1-threads/libclang_rt.builtins.a" > "$tmp/cmake.log" 2>&1 || { cat "$tmp/cmake.log" >&2; exit 1; }
ninja -C "$tmp/build" -j "$JOBS" > "$tmp/ninja.log" 2>&1 || { tail -30 "$tmp/ninja.log" >&2; exit 1; }
rm -rf "$out/sysroot"; mv "$tmp/build/sysroot" "$out/sysroot"
echo "$out: wasm64-wasip1-threads's C library ($(ls "$out/sysroot/lib/wasm64-wasip1-threads" | wc -l) files) and builtins ($(ls "$tmp/rt" | wc -l) objects)"
