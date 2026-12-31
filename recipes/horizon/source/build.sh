#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build.sh <Horizon's source tree> <out folder>: horizon-client.exe for Windows x64 with its atomic loads and stores
# marked (docs/horizon.md#the-build), and the prepared resources beside it as one file.
#   MINGW     an llvm-mingw (its bin has x86_64-w64-mingw32-clang)
#   LIBRARY   a folder for the patched copy of the Rust library (made when it is not there; default: <out>.library)
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); src=$(cd "$1" && pwd); mkdir -p "$2"; out=$(cd "$2" && pwd); : "${MINGW:?an llvm-mingw}"
lib=${LIBRARY:-$out.library}; cd "$src"
if [ ! -d "$lib" ]; then
  cp -R "$(rustc --print sysroot)/lib/rustlib/src/rust/library" "$lib.new"
  patch -d "$lib.new" -p1 < "$here/atomic.patch"; mv "$lib.new" "$lib"
fi
t=x86_64-pc-windows-gnullvm; export PATH="$MINGW/bin:$PATH"
export CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_LINKER=x86_64-w64-mingw32-clang CC_x86_64_pc_windows_gnullvm=x86_64-w64-mingw32-clang \
  CXX_x86_64_pc_windows_gnullvm=x86_64-w64-mingw32-clang++ AR_x86_64_pc_windows_gnullvm=llvm-ar \
  CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_RUSTFLAGS="-C target-cpu=x86-64-v2 -C panic=abort -C target-feature=+crt-static"
# (the standard library built from the patched copy: a stable cargo takes both only so)
export RUSTC_BOOTSTRAP=1 __CARGO_TESTS_ONLY_SRC_ROOT="$lib"
cargo build -Zbuild-std=std,panic_abort --release --target $t -p horizon-client --bin horizon-client --no-default-features --features packed-data
cp "${CARGO_TARGET_DIR:-target}/$t/release/horizon-client.exe" "$out/"
[ -f "$out/data.bin" ] || python3 tools/web/pack.py --out "$out/data.bin"
