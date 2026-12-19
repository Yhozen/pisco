#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d11/build.sh [out dir, default out/d3d11]: the seven Direct3D 11 programs of our own (triangle, cube, rtt,
# compute, textures, msaa, indirect) into <out>/game. Their shaders are HLSL (the .hlsl files here), compiled to DXBC (shader model 5.0) by
# Microsoft's d3dcompiler_47.dll run under the oracle's Wine (hlslc.exe, ours, calls its D3DCompile) and put into
# the programs as bytes (<out>/gen/shaders.h). The DLL is the user's: ezEngine's release has it. Nothing it makes
# goes into the repository.
# Environment: MINGW (llvm-mingw folder), D3DCOMPILER (d3dcompiler_47.dll; default: in ezEngine's release unpacked
# under ~/oracle/ez, as docs/ezengine.md does), ORACLE_DISPLAY (default :81), D3D11_ARCH (x86_64, or i686: the seven
# as 32-bit programs, for base/windows-x86; hlslc.exe stays a 64-bit program, as the DLL is, and the shaders are the
# same bytes; copy.exe, Direct3D 12's, is not built).
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); root=$(cd "$here/../.." && pwd)
out=$(mkdir -p "${1:-$root/out/d3d11}" && cd "${1:-$root/out/d3d11}" && pwd)
MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}; CC=$MINGW/bin/x86_64-w64-mingw32-clang
arch=${D3D11_ARCH:-x86_64}; PCC=$MINGW/bin/$arch-w64-mingw32-clang
[ -x "$PCC" ] || { echo "fixtures/d3d11: no compiler for D3D11_ARCH=$arch ($PCC)" >&2; exit 3; }
D3DCOMPILER=${D3DCOMPILER:-$HOME/oracle/ez/ezEngine.Release.26.9.0/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll}
[ -f "$D3DCOMPILER" ] || { echo "fixtures/d3d11: no d3dcompiler_47.dll (D3DCOMPILER=$D3DCOMPILER)" >&2; exit 3; }
export ORACLE_DISPLAY=${ORACLE_DISPLAY:-:81} ORACLE_SOUND=0 ORACLE_RUN=$out/oracle
mkdir -p "$out/cso" "$out/gen" "$out/game"
"$CC" -O2 "$here/hlslc.c" -o "$out/cso/hlslc.exe"
cp "$D3DCOMPILER" "$out/cso/d3dcompiler_47.dll"
: > "$out/gen/shaders.h.tmp"
for s in triangle_vs triangle_ps triangle_gs cube_vs cube_ps rtt_color_vs rtt_color_ps rtt_tex_vs rtt_tex_ps compute_cs tex_vs tex_array_ps tex_cube_ps tex_level_ps msaa_vs indirect_vs indirect_ps indirect_cs; do
  cp "$here/$s.hlsl" "$out/cso/"
  # a .cso is made again only when its source changed
  if [ ! -f "$out/cso/$s.cso" ] || [ "$here/$s.hlsl" -nt "$out/cso/$s.cso" ]; then
    (cd "$out/cso" && WINEDLLOVERRIDES=d3dcompiler_47=n "$root/tools/oracle-wine/oracle.sh" run d3d11 hlslc.exe "$s.hlsl" "${s##*_}_5_0" "$s.cso" > /dev/null) \
      || { echo "fixtures/d3d11: $s.hlsl did not compile ($out/oracle/run.log)" >&2; exit 1; }
  fi
  { echo "static const unsigned char ${s}[] = {"; od -An -v -tx1 "$out/cso/$s.cso" | sed 's/ \([0-9a-f][0-9a-f]\)/0x\1,/g'; echo "};"; } >> "$out/gen/shaders.h.tmp"
done
mv "$out/gen/shaders.h.tmp" "$out/gen/shaders.h"
for p in triangle cube rtt compute textures msaa indirect; do
  "$PCC" -O2 -I"$out/gen" "$here/$p.c" -o "$out/game/$p.exe" -ld3d11 -ldxgi -ldxguid -luuid -luser32 -lgdi32
done
# and one of Direct3D 12, without shaders (fixtures/d3d12/copy.c: buffer copies and fences): a 64-bit program only
copy=; [ "$arch" = x86_64 ] && { "$CC" -O2 "$root/fixtures/d3d12/copy.c" -o "$out/game/copy.exe" -ld3d12 -ldxguid; copy=" copy.exe"; }
echo "$out/game ($arch): triangle.exe cube.exe rtt.exe compute.exe textures.exe msaa.exe indirect.exe$copy ($(ls "$out"/cso/*.cso | wc -l) shaders)"
