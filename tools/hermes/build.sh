#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/hermes/build.sh <hermes source tarball> <yoga source tarball> <out>: what the React Native runtime
# (rt/react-native, docs/react-native.md) links, built from Meta's sources (tools/setup-toolchain.sh hermes fetches
# them by sha256 from packaging/toolchain.lock and calls this):
#   <out>/bin/hermesc               Hermes's compiler for this machine: JavaScript to its bytecode (rt/react-native/env.js)
#   <out>/lib/libhermesvmlean_a.a   Hermes's VM without its compiler (it runs bytecode only), for wasm32-wasip1-threads
#   <out>/lib/libjsi.a              JSI, the C++ interface React Native's runtimes are reached through
#   <out>/lib/libyoga.a             Yoga, React Native's layout (flexbox)
#   <out>/include                   their headers
# Hermes is patched for WASI (tools/hermes/wasi.patch: what it does for Emscripten, and llvh's files about processes
# and signals left out); what wasi-libc lacks is in tools/hermes/compat. Needs cmake, ninja, python3 and a C++
# compiler for this machine; WASI_SDK (default: ~/tools/wasi-sdk-34.0-<os-cpu>, as tools/build-app.sh finds it).
# About 30 minutes on 4 cores.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
[ $# = 3 ] || { echo "usage: tools/hermes/build.sh <hermes.tar.gz> <yoga.tar.gz> <out>" >&2; exit 2; }
hermes_tar=$(realpath "$1"); yoga_tar=$(realpath "$2"); out=$3
if [ -z "${WASI_SDK:-}" ]; then
  case "$(uname -s)-$(uname -m)" in Darwin-arm64) h=arm64-macos ;; Darwin-*) h=x86_64-macos ;; *-aarch64|*-arm64) h=arm64-linux ;; *) h=x86_64-linux ;; esac
  WASI_SDK=$HOME/tools/wasi-sdk-34.0-$h
fi
export WASI_SDK; [ -x "$WASI_SDK/bin/clang" ] || { echo "no wasi-sdk at $WASI_SDK (tools/setup-toolchain.sh wasi)" >&2; exit 1; }
for t in cmake ninja python3 c++; do command -v $t > /dev/null || { echo "tools/hermes/build.sh needs $t" >&2; exit 1; }; done
work=$(mktemp -d "${TMPDIR:-/tmp}/hermes-build.XXXXXX"); trap 'rm -rf "$work"' EXIT
tar -xzf "$hermes_tar" -C "$work"; tar -xzf "$yoga_tar" -C "$work"
src=$(echo "$work"/hermes-*/); yoga=$(echo "$work"/yoga-*/)
(cd "$src" && patch -s -p1 < "$here/wasi.patch")
jobs=$(nproc 2> /dev/null || sysctl -n hw.ncpu)

# 1. hermesc for this machine (and the host compilers the WebAssembly build imports)
cmake -S "$src" -B "$work/host" -G Ninja -DCMAKE_BUILD_TYPE=Release -DHERMES_ENABLE_TEST_SUITE=OFF \
  -DHERMES_BUILD_APPLE_FRAMEWORK=OFF > "$work/host.log" 2>&1 || { tail -20 "$work/host.log"; exit 1; }
ninja -C "$work/host" -j "$jobs" hermesc > "$work/host-build.log" 2>&1 || { grep -E "error|FAILED" "$work/host-build.log" | head -20; exit 1; }

# 2. the VM and JSI for WebAssembly: C++ exceptions as WebAssembly's (JSI throws), setjmp as the modules'
# (-wasm-enable-sjlj), both with WebAssembly's exception instructions of now (try_table), which wasi-sdk's libc++ is
# built with: a module that mixes them with the legacy ones (try) is refused by Chrome
EH="-fwasm-exceptions -mllvm -wasm-enable-sjlj -mllvm -wasm-use-legacy-eh=false"
F="-matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext $EH"
F="$F -D_WASI_EMULATED_MMAN -D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_PROCESS_CLOCKS -D_WASI_EMULATED_GETPID"
F="$F -I$here/compat -include $here/compat/wasi_compat.h -ffile-prefix-map=$work=."
cmake -S "$src" -B "$work/wasm" -G Ninja -DCMAKE_TOOLCHAIN_FILE="$here/wasi-threads.cmake" -DCMAKE_BUILD_TYPE=Release \
  -DIMPORT_HOST_COMPILERS="$work/host/ImportHostCompilers.cmake" -DHERMES_ENABLE_TEST_SUITE=OFF -DHERMES_ENABLE_DEBUGGER=OFF \
  -DHERMES_UNICODE_LITE=ON -DHERMESVM_ALLOW_CONCURRENT_GC=OFF -DHERMESVM_ALLOW_JIT=0 -DHERMES_ENABLE_TOOLS=OFF \
  -DHERMES_CHECK_NATIVE_STACK=OFF -DHERMESVM_ALLOW_INLINE_ASM=OFF -DHERMES_ALLOW_BOOST_CONTEXT=0 \
  -DCMAKE_C_FLAGS="$F" -DCMAKE_CXX_FLAGS="$F" > "$work/wasm.log" 2>&1 || { tail -20 "$work/wasm.log"; exit 1; }
ninja -C "$work/wasm" -j "$jobs" hermesvmlean_a jsi > "$work/wasm-build.log" 2>&1 || { grep -E "error|FAILED" "$work/wasm-build.log" | head -20; exit 1; }

# 3. Yoga, its sources as they are
W="--target=wasm32-wasip1-threads -matomics -mbulk-memory -msimd128 -mnontrapping-fptoint -msign-ext $EH -pthread -O2 -std=c++20"
mkdir -p "$work/yoga-obj"; n=0
for c in $(cd "$yoga" && find yoga -name '*.cpp' | sort); do
  n=$((n + 1)); "$WASI_SDK/bin/clang++" $W -I"$yoga" -c "$yoga/$c" -o "$work/yoga-obj/$n.o"
done

# 4. put together, then moved into place whole
tmp="$out.part"; rm -rf "$tmp"; mkdir -p "$tmp/bin" "$tmp/lib" "$tmp/include/hermes" "$tmp/include/jsi"
cp "$work/host/bin/hermesc" "$tmp/bin/"
cp "$work/wasm/lib/libhermesvmlean_a.a" "$work/wasm/jsi/libjsi.a" "$tmp/lib/"
"$WASI_SDK/bin/llvm-ar" rcs "$tmp/lib/libyoga.a" "$work"/yoga-obj/*.o
cp "$src"/API/hermes/*.h "$tmp/include/hermes/"; cp -R "$src/public/hermes/Public" "$tmp/include/hermes/"
cp "$src"/API/jsi/jsi/*.h "$tmp/include/jsi/"
(cd "$yoga" && find yoga -name '*.h' | while read -r h; do mkdir -p "$tmp/include/$(dirname "$h")"; cp "$h" "$tmp/include/$h"; done)
cp "$src/LICENSE" "$tmp/LICENSE.hermes"; cp "$yoga/LICENSE" "$tmp/LICENSE.yoga"
rm -rf "$out"; mv "$tmp" "$out"
echo "Hermes, JSI and Yoga in $out"
