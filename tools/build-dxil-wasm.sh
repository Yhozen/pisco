#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-dxil-wasm.sh [folder]: what a page translates Direct3D 12 shaders with (web/browser/dxil-tools.js), as WebAssembly: naga
# (crates/naga-wasm) and dxil-spirv (dxil-wgsl/dxil2spv.cpp with DXIL_SPIRV, by default what tools/setup-toolchain.sh dxil put in
# ~/scratch/deps). Into web/dxil, which the page asks, or the folder given. WASI_SDK: as for the other builds
set -euo pipefail
here=$(cd "$(dirname "$0")/.." && pwd); out=${1:-$here/web/dxil}; mkdir -p "$out"; out=$(cd "$out" && pwd)
D=${DXIL_SPIRV:-$HOME/scratch/deps/dxil-spirv}; W=${WASI_SDK:-$(ls -d "$HOME"/tools/wasi-sdk-*/ | tail -1)}; W=${W%/}
[ -f "$D/CMakeLists.txt" ] || { echo "no dxil-spirv in $D (tools/setup-toolchain.sh dxil)"; exit 1; }
RUSTFLAGS="-C link-arg=-zstack-size=8388608" cargo build --release --locked --quiet --manifest-path "$here/crates/naga-wasm/Cargo.toml" --target wasm32-wasip1 --target-dir "$here/target/naga-wasm"
cp "$here/target/naga-wasm/wasm32-wasip1/release/pisco_naga_wasm.wasm" "$out/naga.wasm"
B=$here/target/dxil-spirv-wasm
cmake -S "$D" -B "$B" -DCMAKE_TOOLCHAIN_FILE="$W/share/cmake/wasi-sdk-p1.cmake" -DCMAKE_BUILD_TYPE=Release -DDXIL_SPIRV_CLI=OFF -DCMAKE_CXX_FLAGS="-fno-exceptions -DNDEBUG" > "$B.log" 2>&1 || { tail -20 "$B.log"; exit 1; }
cmake --build "$B" -j "$(getconf _NPROCESSORS_ONLN)" --target dxil-spirv-c-static >> "$B.log" 2>&1 || { grep -m8 "error" "$B.log"; exit 1; }
libs=$(find "$B" -name "*.a" -printf '%h\n' | sort -u | sed 's/^/-L/')
"$W/bin/clang++" --target=wasm32-wasip1 -O2 -std=c++17 -fno-exceptions -DPISCO_DXIL_LIBRARY -mexec-model=reactor -I"$D" "$here/tools/dxil-wgsl/dxil2spv.cpp" -o "$out/dxil-spirv.wasm" $libs \
  -ldxil-spirv-c-static -ldxil-converter -ldxil-utils -ldxil-debug -lspirv-module -lllvm-bc -lbc-decoder -lglslang-spirv-builder -ldxbc-spirv -Wl,-z,stack-size=8388608,--stack-first,--export=malloc,--export=free,--export=pisco_dxil2spv_wasm,--strip-all
node "$here/tools/native-licenses.mjs" wasm32-wasip1 "$D" "$out/LICENSES.txt" "$here/crates/naga-wasm" "the page's translators of Direct3D 12 shaders (naga.wasm, dxil-spirv.wasm)"
cat "$out/naga.wasm" "$out/dxil-spirv.wasm" | sha256sum | cut -c1-16 > "$out/version.txt"   # (part of the name of the page's store of translations)
ls -l "$out" | awk 'NR>1{print $9, $5}'
