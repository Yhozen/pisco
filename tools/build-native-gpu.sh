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
    to=$out/pisco-native-gpu-$os-$(arch).node; cp "$CARGO_TARGET_DIR/release/$lib" "$to.new"; mv "$to.new" "$to" ;;
  windows)
    mingw=${MINGW:-$(ls -d "$tools"/llvm-mingw-* 2>/dev/null | tail -1)}; [ -x "$mingw/bin/x86_64-w64-mingw32-clang" ] || { echo "no llvm-mingw (MINGW, or tools/setup-toolchain.sh mingw)" >&2; exit 3; }
    # napi's build script links a libnode.dll; the add-on finds Node's functions as it loads (napi's dyn-symbols), so an empty one does
    stub=$CARGO_TARGET_DIR/stub; mkdir -p "$stub"; echo 'int pisco_no_node;' > "$stub/n.c"; "$mingw/bin/x86_64-w64-mingw32-clang" -shared -o "$stub/libnode.dll" "$stub/n.c"
    (cd "$root/crates/native-gpu" && PATH=$mingw/bin:$PATH LIBNODE_PATH=$stub CARGO_TARGET_X86_64_PC_WINDOWS_GNULLVM_LINKER=x86_64-w64-mingw32-clang RUSTFLAGS="-C target-feature=+crt-static" \
      cargo build --release --locked --target x86_64-pc-windows-gnullvm)
    to=$out/pisco-native-gpu-win32-x64.node; cp "$CARGO_TARGET_DIR/x86_64-pc-windows-gnullvm/release/pisco_native_gpu.dll" "$to"
    for d in dxcompiler dxil; do if [ -f "$tools/dxc/bin/x64/$d.dll" ]; then cp "$tools/dxc/bin/x64/$d.dll" "$out/"; else echo "no $d.dll in $tools/dxc: Direct3D 12 without ray queries"; fi; done ;;
  *) echo "tools/build-native-gpu.sh [this | windows]" >&2; exit 2 ;;
esac
ls -la "$to"
