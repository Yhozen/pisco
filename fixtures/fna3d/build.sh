#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/fna3d/build.sh [out dir, default out/fna3d]: fna3d.c, a 32-bit Windows program on SDL2 and FNA3D, into
# <out>/stage: the program, SDL2.dll, and FNA's SpriteEffect.fxb. SDL 2.0.22 (zlib), FNA3D 22.06 with its MojoShader
# (zlib) and FNA's stock effect (MS-PL) are fetched once into $DEPS, the archives and the effect checked by sha256, FNA3D by its
# commit. Nothing it makes goes into the repository. Environment: MINGW, DEPS (default ~/scratch/deps), JOBS.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); out=${1:-$here/../../out/fna3d}; stage=$out/stage; mkdir -p "$stage" "$out/o"
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/i686-w64-mingw32-clang
[ -x "$CC" ] || { echo "fixtures/fna3d: no llvm-mingw at MINGW=$MINGW (tools/setup-toolchain.sh mingw)" >&2; exit 3; }
D=${DEPS:-$HOME/scratch/deps}; mkdir -p "$D"; SDL=$D/SDL2-2.0.22/i686-w64-mingw32; F=$D/FNA3D-22.06
sum() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
fetch() { curl -fsSL --retry 5 --retry-all-errors --connect-timeout 30 -o "$3.part" "$1"; [ "$(sum "$3.part")" = "$2" ] || { echo "fixtures/fna3d: $1 is another file" >&2; exit 1; }; mv "$3.part" "$3"; }
if [ ! -f "$SDL/bin/SDL2.dll" ]; then
  fetch https://github.com/libsdl-org/SDL/releases/download/release-2.0.22/SDL2-devel-2.0.22-mingw.tar.gz \
    0e91e35973366aa1e6f81ee368924d9b4f93f9da4d2f2a89ec80b06eadcf23d1 "$D/SDL2-devel-2.0.22-mingw.tar.gz"
  tar -xzf "$D/SDL2-devel-2.0.22-mingw.tar.gz" -C "$D"
fi
[ -f "$D/SpriteEffect.fxb" ] || fetch https://raw.githubusercontent.com/FNA-XNA/FNA/22.06/src/Graphics/Effect/StockEffects/FXB/SpriteEffect.fxb \
  ebed64c8f19e79ebc31148ee3ac8c32dca309e8e0145f698f7348e3741dd8c56 "$D/SpriteEffect.fxb"
if [ ! -f "$F/MojoShader/mojoshader.c" ]; then
  rm -rf "$F.part"; git clone -q --depth 1 --branch 22.06 https://github.com/FNA-XNA/FNA3D "$F.part" 2> "$out/clone.log" || { echo "fixtures/fna3d: FNA3D did not clone: $(tail -n 1 "$out/clone.log")" >&2; exit 1; }
  [ "$(git -C "$F.part" rev-parse HEAD)" = 694cbfb2d169922d2edc6a0a39c841315b0a28a0 ] || { echo "fixtures/fna3d: FNA3D 22.06 is another commit" >&2; exit 1; }
  git -C "$F.part" submodule update -q --init --depth 1 MojoShader; mv "$F.part" "$F"
fi
# FNA3D's own choices (its CMakeLists.txt), with Direct3D 11 alone
DEF="-DFNA3D_DRIVER_D3D11 -DMOJOSHADER_NO_VERSION_INCLUDE -DMOJOSHADER_USE_SDL_STDLIB -DMOJOSHADER_EFFECT_SUPPORT -DMOJOSHADER_DEPTH_CLIPPING
  -DMOJOSHADER_FLIP_RENDERTARGET -DMOJOSHADER_XNA4_VERTEX_TEXTURES -DSUPPORT_PROFILE_ARB1=0 -DSUPPORT_PROFILE_ARB1_NV=0 -DSUPPORT_PROFILE_BYTECODE=0
  -DSUPPORT_PROFILE_D3D=0 -DSUPPORT_PROFILE_METAL=0 -DSUPPORT_PROFILE_SPIRV=0 -DSUPPORT_PROFILE_GLSPIRV=0"
CF="-O2 -w $(echo $DEF) -I$F/include -I$F/src -I$F/MojoShader -I$SDL/include/SDL2"
e=$stage/fna3d.exe
# (linked again only when a source is newer, so the lifted app stays current)
if [ ! -f "$e" ] || [ "$here/fna3d.c" -nt "$e" ] || [ "$here/build.sh" -nt "$e" ]; then
  for f in src/FNA3D src/FNA3D_Driver_D3D11 src/FNA3D_Image src/FNA3D_PipelineCache src/FNA3D_Tracing MojoShader/mojoshader MojoShader/mojoshader_effects \
    MojoShader/mojoshader_common MojoShader/mojoshader_d3d11 MojoShader/profiles/mojoshader_profile_common MojoShader/profiles/mojoshader_profile_glsl \
    MojoShader/profiles/mojoshader_profile_hlsl; do echo $f; done |
    xargs -P "${JOBS:-2}" -I{} sh -c '"$0" $1 -c "$2/{}.c" -o "$3/$(basename {}).o"' "$CC" "$CF" "$F" "$out/o"
  cp "$SDL/bin/SDL2.dll" "$D/SpriteEffect.fxb" "$stage/"   # (before the exe, whose being there says the folder is whole)
  "$CC" $CF "$here/fna3d.c" "$out"/o/*.o -o "$e" -L"$SDL/lib" -lSDL2 -ldxguid
fi
echo "$e"
