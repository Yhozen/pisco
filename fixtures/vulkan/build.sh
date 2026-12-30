#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/vulkan/build.sh [out dir, default out/vulkan]: the six Vulkan programs of our own (vkcopy, vktriangle,
# vkcompute, vktextures, vkdepth, vkpush) and vkrays (ray queries), each from one portable C file:
# - as Windows programs into <out>/game (llvm-mingw; Vulkan's headers from Khronos's Vulkan-Headers, by default
#   Homebrew's vulkan-headers, VULKAN_HEADERS=<include dir> other ones; the import library libvulkan-1.a made from
#   vulkan-1.def by llvm-dlltool into <out>/lib);
#   and two benchmarks, vkdraws and vksets, and vkwindow (a window and its input), as Windows programs only (how to run them: the top of each);
# - for this machine into <out>/native, the oracle, when there is a C compiler (cc) and a Vulkan loader
#   (VULKAN_LOADER=<lib dir>, default Homebrew's /opt/homebrew/lib, or /usr/lib/x86_64-linux-gnu and the like).
# Their shaders are GLSL (the .vert, .frag and .comp files here), compiled to SPIR-V for Vulkan 1.1 by glslangValidator
# into C arrays (<out>/gen/<name>_<stage>.h), checked by spirv-val when it is there. Nothing it makes goes into the
# repository.
# `build.sh can` says whether it can run here. On Ubuntu: apt install glslang-tools libvulkan-dev (headers and loader).
# Environment: MINGW (llvm-mingw folder), VULKAN_HEADERS, VULKAN_LOADER, NATIVE=0 (no native programs).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/x86_64-w64-mingw32-clang
progs="vkcopy vktriangle vkcompute vktextures vkdepth vkpush"
rays="vkrays"   # (a program for a device with ray queries: tests/gfx/rays.sh)
benches="vkdraws vksets vkwindow"   # (Windows programs only: they present every frame; tests/gfx/vulkan.sh does not run them. vkwindow: tests/gfx/window.sh)
headers=${VULKAN_HEADERS:-}
if [ -z "$headers" ]; then
  for h in /opt/homebrew/opt/vulkan-headers/include /usr/local/opt/vulkan-headers/include /usr/include; do
    [ -f "$h/vulkan/vulkan_core.h" ] && { headers=$h; break; }
  done
fi
[ -n "$headers" ] && [ -f "$headers/vulkan/vulkan_core.h" ] || { echo "no Vulkan headers (Ubuntu's libvulkan-dev, or VULKAN_HEADERS=<dir with vulkan/vulkan_core.h>)" >&2; exit 3; }
command -v glslangValidator > /dev/null || { echo "no glslangValidator (Ubuntu's glslang-tools, Homebrew's glslang)" >&2; exit 3; }
[ -x "$CC" ] || { echo "no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
[ "${1:-}" != can ] || exit 0
out=$(mkdir -p "${1:-$root/out/vulkan}" && cd "${1:-$root/out/vulkan}" && pwd)
mkdir -p "$out/gen" "$out/game" "$out/lib" "$out/include"
# only Vulkan's own folders (a /usr/include must not reach the Windows compiler)
for d in vulkan vk_video; do [ -d "$headers/$d" ] && ln -sfn "$headers/$d" "$out/include/$d"; done

# the shaders: a header is made again only when its source changed
for s in triangle.vert triangle.frag compute.comp tables.comp textures.vert textures.frag depth.vert depth.frag push.vert \
         push.frag fog.frag sets.vert sets.frag skin.comp rays.comp; do
  name=${s%.*}_${s##*.}
  if [ ! -f "$out/gen/$name.h" ] || [ "$here/$s" -nt "$out/gen/$name.h" ]; then
    glslangValidator -V --target-env vulkan1.1 -o "$out/gen/$name.spv" "$here/$s" > "$out/gen/$name.log" 2>&1 \
      || { cat "$out/gen/$name.log" >&2; echo "fixtures/vulkan: $s did not compile" >&2; exit 1; }
    if command -v spirv-val > /dev/null; then spirv-val --target-env vulkan1.1 "$out/gen/$name.spv" || { echo "fixtures/vulkan: $s: spirv-val refuses it" >&2; exit 1; }; fi
    glslangValidator -V --target-env vulkan1.1 --vn "$name" -o "$out/gen/$name.h.tmp" "$here/$s" > /dev/null
    mv "$out/gen/$name.h.tmp" "$out/gen/$name.h"
  fi
done

# Windows: the import library, then the programs
# (an exe is linked again only when one of its inputs is newer, so the lifted apps of tests/gfx/vulkan.sh stay current)
[ "$out/lib/libvulkan-1.a" -nt "$here/vulkan-1.def" ] || "$MINGW/bin/llvm-dlltool" -m i386:x86-64 -d "$here/vulkan-1.def" -l "$out/lib/libvulkan-1.a"
for p in $progs $rays $benches; do
  e=$out/game/$p.exe
  if [ -f "$e" ] && [ -z "$(find "$here/$p.c" "$here/common.h" "$out"/gen/*.h "$out/lib/libvulkan-1.a" -newer "$e" 2>/dev/null | head -1)" ]; then continue; fi
  "$CC" -O2 -Wall -Wno-unused-function -isystem "$out/include" -I"$here" -I"$out/gen" "$here/$p.c" -o "$out/game/$p.exe" -L"$out/lib" -lvulkan-1 -luser32
done
echo "$out/game: $(for p in $progs $rays $benches; do printf '%s.exe ' $p; done)($(ls "$out"/gen/*.spv | wc -l | tr -d ' ') shaders)"

# this machine's, the oracle
[ "${NATIVE:-1}" = 1 ] || exit 0
loader=${VULKAN_LOADER:-}
if [ -z "$loader" ]; then
  for l in /opt/homebrew/lib /usr/local/lib /usr/lib/x86_64-linux-gnu /usr/lib/aarch64-linux-gnu /usr/lib64 /usr/lib; do
    if [ -e "$l/libvulkan.dylib" ] || [ -e "$l/libvulkan.so" ] || [ -e "$l/libvulkan.so.1" ]; then loader=$l; break; fi
  done
fi
if ! command -v cc > /dev/null || [ -z "$loader" ]; then echo "fixtures/vulkan: no native programs (no cc, or no Vulkan loader: VULKAN_LOADER)"; exit 0; fi
mkdir -p "$out/native"
lib=-lvulkan; [ -e "$loader/libvulkan.dylib" ] || [ -e "$loader/libvulkan.so" ] || lib=-l:libvulkan.so.1
for p in $progs $rays; do
  cc -O2 -Wall -Wno-unused-function -isystem "$out/include" -I"$here" -I"$out/gen" "$here/$p.c" -o "$out/native/$p" -L"$loader" $lib -Wl,-rpath,"$loader"
done
echo "$out/native: $progs $rays (Vulkan loader in $loader)"
