#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/build-native-gpu.sh [this | windows]: the native host's WebGPU (crates/native-gpu: wgpu as a Node add-on;
# docs/native-host.md) into target/native-gpu/pisco-native-gpu-<platform>-<arch>.node, where web/gpu/native.mjs looks.
#   this     for this machine (the default)
#   windows  for 64-bit Windows, from Linux: with llvm-mingw (MINGW, else tools/setup-toolchain.sh mingw's) and Rust's target
#            x86_64-pc-windows-gnullvm (rustup target add). Direct3D 12's ray queries need Microsoft's shader compiler: its two
#            DLLs are copied beside the add-on from TOOLS/dxc when tools/setup-toolchain.sh dxc put them there (Vulkan
#            needs none of it).
# Environment: CARGO_TARGET_DIR (default target/native-gpu/build), MINGW, TOOLS (default ~/tools).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$root/target/native-gpu; tools=${TOOLS:-$HOME/tools}; mkdir -p "$out"
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$out/build}
command -v cargo > /dev/null || { [ -f "$HOME/.cargo/env" ] && . "$HOME/.cargo/env"; }
arch() { case $(uname -m) in x86_64) echo x64;; aarch64|arm64) echo arm64;; *) uname -m;; esac; }
case ${1:-this} in
  this)
    # (on a Mac nothing is stripped: what Rust's strip leaves there macOS 27 does not load, "mis-aligned LINKEDIT string pool")
    over=()
    if [ "$(uname)" = Darwin ]; then
      export CARGO_PROFILE_RELEASE_STRIP=none
      # wgpu's Metal half with crates/native-gpu/wgpu-hal-metal.patch (what for: the patch says it), in place of the crate as it is
      hal=$(cd "$root/crates/native-gpu" && cargo metadata --locked --format-version 1 | node -pe 'JSON.parse(require("fs").readFileSync(0)).packages.find((p) => p.name === "wgpu-hal").manifest_path.replace(/.Cargo.toml$/, "")')
      if ! cmp -s "$root/crates/native-gpu/wgpu-hal-metal.patch" "$out/wgpu-hal/pisco.patch" || [ "$(cat "$out/wgpu-hal/pisco.from")" != "$hal" ]; then
        rm -rf "$out/wgpu-hal" "$out/wgpu-hal.new"; cp -R "$hal" "$out/wgpu-hal.new"; patch -s -d "$out/wgpu-hal.new" -p1 < "$root/crates/native-gpu/wgpu-hal-metal.patch"
        echo "$hal" > "$out/wgpu-hal.new/pisco.from"; cp "$root/crates/native-gpu/wgpu-hal-metal.patch" "$out/wgpu-hal.new/pisco.patch"; mv "$out/wgpu-hal.new" "$out/wgpu-hal"
      fi
      over=(--config "paths = ['$out/wgpu-hal']")
    fi
    (cd "$root/crates/native-gpu" && cargo build --release --locked ${over[@]+"${over[@]}"})
    if [ "$(uname)" = Darwin ]; then lib=libpisco_native_gpu.dylib os=darwin; else lib=libpisco_native_gpu.so os=linux; fi
    triple=$(rustc -vV | sed -n 's/^host: //p')
    to=$out/pisco-native-gpu-$os-$(arch).node; cp "$CARGO_TARGET_DIR/release/$lib" "$to.new"; mv "$to.new" "$to" ;;
  windows)
    mingw=${MINGW:-$(ls -d "$tools"/llvm-mingw-* 2>/dev/null | tail -1)}; [ -x "$mingw/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw (MINGW, or tools/setup-toolchain.sh mingw)" >&2; exit 3; }
    # napi's build script links a libnode.dll; the add-on finds Node's functions as it loads (napi's dyn-symbols), so an empty one does
    stub=$CARGO_TARGET_DIR/stub; mkdir -p "$stub"; echo 'int pisco_no_node;' > "$stub/n.c"; "$mingw/bin/x86_64-w64-mingw32-clang" -shared -o "$stub/libnode.dll" "$stub/n.c"
    (cd "$root/crates/native-gpu" && PATH=$mingw/bin:$PATH LIBNODE_PATH=$stub CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_LINKER=x86_64-w64-mingw32-clang RUSTFLAGS="-C target-feature=+crt-static" \
      cargo build --release --locked --target x86_64-pc-windows-gnullvm)
    triple=x86_64-pc-windows-gnullvm
    to=$out/pisco-native-gpu-win32-x64.node; cp "$CARGO_TARGET_DIR/x86_64-pc-windows-gnullvm/release/pisco_native_gpu.dll" "$to"
    for d in dxcompiler dxil; do if [ -f "$tools/dxc/bin/x64/$d.dll" ]; then cp "$tools/dxc/bin/x64/$d.dll" "$out/"; else echo "no $d.dll in $tools/dxc: Direct3D 12 without ray queries"; fi; done ;;
  *) echo "tools/build-native-gpu.sh [this | windows]" >&2; exit 2 ;;
esac
# The translator of DXIL as a library beside it (tools/dxil-wgsl/dxil2spv.cpp), so that the native host translates a shader model 6
# shader as the app makes it: from dxil-spirv's source (DXIL_SPIRV, default what tools/setup-toolchain.sh dxil put in ~/scratch/deps)
D=${DXIL_SPIRV:-$HOME/scratch/deps/dxil-spirv}
if [ ! -f "$D/CMakeLists.txt" ]; then D=; echo "no dxil-spirv in ${DXIL_SPIRV:-~/scratch/deps/dxil-spirv} (tools/setup-toolchain.sh dxil): no shader of shader model 6 is translated as an app runs"
else
  B=$CARGO_TARGET_DIR/dxil-spirv-${1:-this}; how=(-DCMAKE_BUILD_TYPE=Release -DDXIL_SPIRV_CLI=OFF -DCMAKE_POSITION_INDEPENDENT_CODE=ON) cxx=${CXX:-c++} ld=(-shared -fPIC) lib=pisco-dxil.so
  if [ "$(uname)" = Darwin ]; then lib=pisco-dxil.dylib; fi
  if [ "${1:-this}" = windows ]; then
    cxx=$mingw/bin/x86_64-w64-mingw32-clang++ ld=(-shared -static) lib=pisco-dxil.dll
    how+=(-DCMAKE_SYSTEM_NAME=Windows -DCMAKE_SYSTEM_PROCESSOR=AMD64 "-DCMAKE_C_COMPILER=$mingw/bin/x86_64-w64-mingw32-clang" "-DCMAKE_CXX_COMPILER=$cxx" "-DCMAKE_RC_COMPILER=$mingw/bin/x86_64-w64-mingw32-windres")
  fi
  cmake -S "$D" -B "$B" "${how[@]}" > /dev/null; cmake --build "$B" -j "$(getconf _NPROCESSORS_ONLN)" --target dxil-spirv-c-static > "$B/build.log" 2>&1 || { tail -20 "$B/build.log" >&2; exit 1; }
  "$cxx" -O2 -std=c++17 -DPISCO_DXIL_LIBRARY "${ld[@]}" -I"$D" "$root/tools/dxil-wgsl/dxil2spv.cpp" -o "$out/$lib.new" -L"$B" -L"$B/bc" -L"$B/third_party" \
    -ldxil-spirv-c-static -ldxil-converter -ldxil-utils -ldxil-debug -lspirv-module -lllvm-bc -lbc-decoder -lglslang-spirv-builder -ldxbc-spirv -s; mv "$out/$lib.new" "$out/$lib"; ls -la "$out/$lib"
fi
# The licences of what is in both, which go with them into a kit
node "$root/tools/native-licenses.mjs" "$triple" "$D" "${to%.node}.LICENSES.txt"
ls -la "$to"
