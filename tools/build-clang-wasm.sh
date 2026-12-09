#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/build-clang-wasm.sh [step...]: clang and lld for wasm32-wasip1, one multi-call module (LLVM's llvm-driver: argv[0]
# or the first argument says which, "clang" or "wasm-ld"), from the LLVM of wasi-sdk 34 and with its settings, so that
# `clang --version` reads as wasi-sdk's and the objects it makes are wasi-sdk's clang's (docs/building-in-the-page.md, BP4).
# After YoWASP's recipe (https://github.com/YoWASP/clang, build.sh): LLVM's tablegens built for this machine, then
# LLVM, clang and lld cross-compiled by wasi-sdk 34 for wasm32-wasip1, single-threaded, with YoWASP's port of LLVM's
# Support library to WASI (tools/clang-wasm/llvm-wasi.patch). Only the WebAssembly target.
# Steps (default: all): source  LLVM at wasi-sdk 34's commit, fetched shallowly, the patch applied
#                       native  llvm-tblgen, llvm-min-tblgen and clang-tblgen for this machine
#                       wasm    the cross build: $OUT/clang-wasm-<short sha>.wasm and its .sha256
#                       licenses  $OUT/clang-wasm-<short sha>-LICENSES.txt: what the module is made of and under which
#                               licences (LLVM, clang, lld; libc++, libc++abi and compiler-rt's builtins, wasi-libc and
#                               its cloudlibc and musl, which wasi-sdk's sysroot links into it), and its .sha256
# Environment: WORK (default ~/scratch/clang-wasm: the source and the two builds), OUT (default $WORK/out), WASI_SDK
# (default ~/tools/wasi-sdk-34.0-<os-cpu>: tools/setup-toolchain.sh wasi), JOBS (default nproc). ccache is used when
# it is there. Needs cmake 3.20 or later, ninja (both from PyPI into $WORK/.venv when missing), git, python3, a C++
# compiler. About 80 minutes on 4 cores, an hour on a GitHub runner.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
LLVM_COMMIT=895aa2c896ada719451be2e3673c83da8ddf1141   # wasi-sdk 34's src/llvm-project
LLVM_REPO=https://github.com/llvm/llvm-project
SHORT=${LLVM_COMMIT:0:7}
case "$(uname -s)-$(uname -m)" in Darwin-arm64) HOST=arm64-macos ;; Darwin-*) HOST=x86_64-macos ;; *-aarch64|*-arm64) HOST=arm64-linux ;; *) HOST=x86_64-linux ;; esac
WORK=${WORK:-$HOME/scratch/clang-wasm}; OUT=${OUT:-$WORK/out}; W=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$HOST}
JOBS=${JOBS:-$(nproc 2> /dev/null || sysctl -n hw.ncpu)}
SRC=$WORK/llvm-src
mkdir -p "$WORK" "$OUT"; WORK=$(cd "$WORK" && pwd); OUT=$(cd "$OUT" && pwd); SRC=$WORK/llvm-src
[ -x "$W/bin/clang" ] || { echo "no wasi-sdk 34 in $W: tools/setup-toolchain.sh wasi, or WASI_SDK" >&2; exit 1; }
command -v ninja > /dev/null || {
  [ -x "$WORK/.venv/bin/ninja" ] || { python3 -m venv "$WORK/.venv"; "$WORK/.venv/bin/pip" install -q ninja==1.13.2 cmake==4.5.1; }
  export PATH=$WORK/.venv/bin:$PATH; }
# (ccache caches no compile that uses a precompiled header: with it, there are none)
launcher=(); command -v ccache > /dev/null && launcher=(-DCMAKE_C_COMPILER_LAUNCHER=ccache -DCMAKE_CXX_COMPILER_LAUNCHER=ccache -DCMAKE_DISABLE_PRECOMPILE_HEADERS=ON)

for step in ${*:-source native wasm licenses}; do case $step in
  source)
    # (a fetch of the one commit: about 300 MB, not the history's 5 GB)
    if [ "$(git -C "$SRC" rev-parse HEAD 2> /dev/null)" != $LLVM_COMMIT ]; then
      rm -rf "$SRC"; git init -q "$SRC"; git -C "$SRC" remote add origin $LLVM_REPO
      git -C "$SRC" fetch -q --depth 1 origin $LLVM_COMMIT; git -C "$SRC" checkout -q FETCH_HEAD
    fi
    git -C "$SRC" checkout -q -- .; git -C "$SRC" apply "$root/tools/clang-wasm/llvm-wasi.patch"
    echo "source: LLVM $LLVM_COMMIT, tools/clang-wasm/llvm-wasi.patch applied" ;;
  native)
    cmake -S "$SRC/llvm" -B "$WORK/native" -G Ninja "${launcher[@]}" -DCMAKE_BUILD_TYPE=Release \
      -DLLVM_TARGETS_TO_BUILD=WebAssembly -DLLVM_ENABLE_PROJECTS=clang -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF \
      -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF \
      -DCLANG_INCLUDE_TESTS=OFF -DCLANG_BUILD_TOOLS=OFF > "$WORK/native.cmake.log"
    ninja -C "$WORK/native" -j "$JOBS" llvm-tblgen llvm-min-tblgen clang-tblgen
    echo "native: $(ls "$WORK/native/bin" | tr '\n' ' ')" ;;
  wasm)
    # Every tool but the multi-call driver off: what is left in it is clang and lld (and their other names)
    off=()
    for d in "$SRC"/llvm/tools/*/; do n=$(basename "$d"); [ "$n" = llvm-driver ] && continue
      off+=("-DLLVM_TOOL_$(echo "$n" | tr 'a-z-' 'A-Z_')_BUILD=OFF"); done
    for d in "$SRC"/clang/tools/*/; do n=$(basename "$d"); [ "$n" = driver ] && continue
      off+=("-DCLANG_TOOL_$(echo "$n" | tr 'a-z-' 'A-Z_')_BUILD=OFF"); done
    # The host program (not what it makes): small, single-threaded, mmap emulated (LLVM calls it on paths not taken
    # here), a stack of 8 MiB first (C++ parsing is deep), memory up to 4 GiB. No setjmp (wasi-sdk's needs exception
    # handling): a crash is a trap, as YoWASP's.
    cflags="-D_WASI_EMULATED_MMAN -ffile-prefix-map=$SRC=/llvm-project -ffile-prefix-map=$WORK/wasm=/llvm-build"
    ldflags="-lwasi-emulated-mman -Wl,--max-memory=4294967296 -Wl,-z,stack-size=8388608 -Wl,--stack-first -Wl,--strip-all"
    # What makes it wasi-sdk 34's clang: its LLVM, its version suffix (-wasi-sdk, from wasi-sdk's
    # cmake/wasi-sdk-toolchain.cmake), the repository and revision of its --version line (git describes a shallow
    # fetch as it does wasi-sdk's submodule, but said here, they do not depend on it), its default target, assertions
    # off (wasi-sdk's MinSizeRel), the WebAssembly target only, no zlib or zstd.
    cmake -S "$SRC/llvm" -B "$WORK/wasm" -G Ninja "${launcher[@]}" \
      -DCMAKE_TOOLCHAIN_FILE="$W/share/cmake/wasi-sdk-p1.cmake" -DWASI_SDK_PREFIX="$W" \
      -DCMAKE_C_FLAGS="$cflags" -DCMAKE_CXX_FLAGS="$cflags" -DCMAKE_EXE_LINKER_FLAGS="$ldflags" \
      -DLLVM_NATIVE_TOOL_DIR="$WORK/native/bin" -DLLVM_TABLEGEN="$WORK/native/bin/llvm-tblgen" \
      -DCLANG_TABLEGEN="$WORK/native/bin/clang-tblgen" -DLLVM_HOST_TRIPLE=wasm32-unknown-wasip1 \
      -DCMAKE_BUILD_TYPE=MinSizeRel -DLLVM_ENABLE_ASSERTIONS=OFF \
      -DLLVM_VERSION_SUFFIX=-wasi-sdk -DLLVM_FORCE_VC_REPOSITORY=$LLVM_REPO -DLLVM_FORCE_VC_REVISION=$LLVM_COMMIT \
      -DLLVM_TARGETS_TO_BUILD=WebAssembly -DLLVM_DEFAULT_TARGET_TRIPLE=wasm32-wasip1 \
      -DLLVM_ENABLE_PROJECTS="clang;lld" -DLLVM_ENABLE_ZLIB=OFF -DLLVM_ENABLE_ZSTD=OFF -DLLVM_ENABLE_LIBXML2=OFF \
      -DLLVM_ENABLE_LIBEDIT=OFF -DLLVM_ENABLE_LIBPFM=OFF -DLLVM_ENABLE_THREADS=OFF \
      -DLLVM_ENABLE_PIC=OFF -DLLVM_BUILD_STATIC=ON -DBUILD_SHARED_LIBS=OFF -DHAVE_SETJMP=OFF \
      -DLLVM_INCLUDE_TESTS=OFF -DLLVM_INCLUDE_BENCHMARKS=OFF -DLLVM_INCLUDE_EXAMPLES=OFF -DLLVM_INCLUDE_DOCS=OFF \
      -DLLVM_INCLUDE_UTILS=OFF -DLLVM_BUILD_UTILS=OFF -DLLVM_INCLUDE_RUNTIMES=OFF -DLLVM_BUILD_TOOLS=OFF \
      -DLLVM_TOOL_LLVM_DRIVER_BUILD=ON "${off[@]}" \
      -DCLANG_ENABLE_ARCMT=OFF -DCLANG_ENABLE_STATIC_ANALYZER=OFF -DCLANG_ENABLE_OBJC_REWRITER=OFF -DCLANG_INCLUDE_TESTS=OFF \
      -DCLANG_INCLUDE_DOCS=OFF -DCLANG_BUILD_TOOLS=OFF -DCLANG_PLUGIN_SUPPORT=OFF -DCLANG_LINKS_TO_CREATE="clang;clang++" \
      -DLLD_BUILD_TOOLS=OFF > "$WORK/wasm.cmake.log" || { tail -40 "$WORK/wasm.cmake.log" >&2; exit 1; }
    ninja -C "$WORK/wasm" -j "$JOBS" llvm-driver
    m=$WORK/wasm/bin/llvm.wasm; [ -f "$m" ] || m=$WORK/wasm/bin/llvm
    cp "$m" "$OUT/clang-wasm-$SHORT.wasm"
    (cd "$OUT" && { command -v sha256sum > /dev/null && sha256sum "clang-wasm-$SHORT.wasm" || shasum -a 256 "clang-wasm-$SHORT.wasm"; } > "clang-wasm-$SHORT.wasm.sha256")
    echo "wasm: $OUT/clang-wasm-$SHORT.wasm, $(wc -c < "$OUT/clang-wasm-$SHORT.wasm") bytes, sha256 $(cut -d' ' -f1 "$OUT/clang-wasm-$SHORT.wasm.sha256")" ;;
  licenses)
    # wasi-libc's notices: its source at wasi-sdk 34's commit, by packaging/toolchain.lock (url and sha256)
    lock() { awk -v t="[$1]" -v k="$2" -v f="$3" '$0 == t {on = 1; next} /^\[/ {on = 0}
      on && $1 == k { if (match($0, f " = \"[^\"]*\"")) { v = substr($0, RSTART, RLENGTH); sub(/^[^"]*"/, "", v); sub(/"$/, "", v); print v; exit } }' "$root/packaging/toolchain.lock"; }
    url=$(lock wasi-libc source url); sum=$(lock wasi-libc source sha256); dir=$(lock wasi-libc source dir)
    tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
    curl -fsSL --retry 5 -o "$tmp/libc.tar.gz" "$url"
    got=$( (command -v sha256sum > /dev/null && sha256sum "$tmp/libc.tar.gz" || shasum -a 256 "$tmp/libc.tar.gz") | cut -d' ' -f1)
    [ "$got" = "$sum" ] || { echo "$url: sha256 $got, packaging/toolchain.lock says $sum" >&2; exit 1; }
    tar -xzf "$tmp/libc.tar.gz" -C "$tmp" "$dir/LICENSE" "$dir/LICENSE-APACHE" "$dir/LICENSE-APACHE-LLVM" "$dir/LICENSE-MIT" "$dir/libc-bottom-half/cloudlibc/LICENSE" "$dir/libc-top-half/musl/COPYRIGHT"
    L=$OUT/clang-wasm-$SHORT-LICENSES.txt
    {
      echo "clang-wasm-$SHORT.wasm: clang and lld for wasm32-wasip1, one module, built by tools/build-clang-wasm.sh of"
      echo "https://github.com/Yhozen/pisco from LLVM $LLVM_COMMIT ($LLVM_REPO) with"
      echo "tools/clang-wasm/llvm-wasi.patch (YoWASP's port of LLVM's Support library to WASI, under LLVM's licence), and"
      echo "linked with wasi-sdk 34's wasm32-wasip1 sysroot: libc++ and libc++abi (LLVM), compiler-rt's builtins (LLVM) and"
      echo "wasi-libc ($url), which holds cloudlibc and musl. Their licences follow, each under its path."
      for f in llvm/LICENSE.TXT clang/LICENSE.TXT lld/LICENSE.TXT libcxx/LICENSE.TXT libcxxabi/LICENSE.TXT compiler-rt/LICENSE.TXT; do
        printf '\n\n==== llvm-project/%s ====\n\n' "$f"; cat "$SRC/$f"; done
      for f in LICENSE LICENSE-APACHE LICENSE-APACHE-LLVM LICENSE-MIT libc-bottom-half/cloudlibc/LICENSE libc-top-half/musl/COPYRIGHT; do
        printf '\n\n==== wasi-libc/%s ====\n\n' "$f"; cat "$tmp/$dir/$f"; done
    } > "$L"
    (cd "$OUT" && { command -v sha256sum > /dev/null && sha256sum "${L##*/}" || shasum -a 256 "${L##*/}"; } > "${L##*/}.sha256")
    echo "licenses: $L, $(wc -c < "$L") bytes, sha256 $(cut -d' ' -f1 "$L.sha256")" ;;
  *) echo "unknown step: $step (source, native, wasm, licenses)" >&2; exit 2 ;;
esac; done
