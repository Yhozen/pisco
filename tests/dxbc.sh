#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/dxbc.sh: Direct3D 11's shader bytecode (DXBC, shader models 4.0 to 5.0) to WGSL, by tools/dxbc-wgsl/dxbc2wgsl.mjs
# through tools/shader-prep.mjs (docs/ezengine.md#the-shaders-sh).
#   1. fixtures/dxbc's HLSL, compiled to DXBC by Microsoft's D3DCompile (the d3dcompiler_47.dll of ezEngine's
#      release, under Wine; tools/dxbc-wgsl/hlslc.c, built with llvm-mingw)
#   2. those and the release's 234 cached shaders (Output/ShaderCache/DX11_SM50) translated, every WGSL validated by
#      naga; its two geometry shaders are counted as not translatable (WebGPU has no geometry stage)
#   3. with Chrome: every WGSL made into a pipeline by Chrome's WebGPU (SwiftShader), and fixtures/dxbc/cs_ops.hlsl
#      run: its 256 words must be what Direct3D 11 under Wine wrote (fixtures/dxbc/cs_ops.expected,
#      tools/dxbc-wgsl/record.sh)
# Environment: EZ_ZIP (default ~/games/ezEngine.Release.26.9.0.zip), MINGW (llvm-mingw), CHROME (default google-chrome)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$root/out/dxbc; mkdir -p "$out"
EZ_ZIP=${EZ_ZIP:-$HOME/games/ezEngine.Release.26.9.0.zip}; MINGW=${MINGW:-$HOME/tools/llvm-mingw-20261117-ucrt-ubuntu-22.04-x86_64}
ez=$out/ez/ezEngine.Release.26.9.0; cache=$ez/Output/ShaderCache/DX11_SM50
if [ ! -f "$ez/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll" ]; then
  rm -rf "$out/ez"; mkdir -p "$out/ez"
  unzip -q -o "$EZ_ZIP" 'ezEngine.Release.26.9.0/Output/ShaderCache/DX11_SM50/*.ezShaderStage' 'ezEngine.Release.26.9.0/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll' -d "$out/ez"
fi
# 1. the fixtures
"$MINGW/bin/x86_64-w64-mingw32-clang" -O1 -Wall -Werror -o "$out/hlslc.exe" "$root/tools/dxbc-wgsl/hlslc.c"
(
  export WINEDLLOVERRIDES=d3dcompiler_47=n
  . "$root/tools/oracle-wine/env.sh"; export WINEPREFIX=$ORACLE_HOME/prefix-tools XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/tmp}
  [ -d "$WINEPREFIX" ] || { wineboot -i > /dev/null 2>&1; wineserver -w; }
  dll="Z:$ez/Output/Bin/WinVs2026Dev64/d3dcompiler_47.dll"
  for s in "cs_5_0 main cs_ops cs_ops" "vs_5_0 vs vs_ps vs" "ps_5_0 ps vs_ps ps"; do set -- $s
    wine "$out/hlslc.exe" "$dll" "$1" "$2" "Z:$root/fixtures/dxbc/$3.hlsl" "Z:$out/$4.dxbc" > "$out/$4.log" 2>&1 || { cat "$out/$4.log"; exit 1; }
  done
)
# 2. translated and validated
rm -rf "$out/shaders" "$out/ez-shaders"
node "$root/tools/shader-prep.mjs" "$out"/{cs_ops,vs,ps}.dxbc --out "$out/shaders" 2> "$out/prep.log" | sed 's/ -> .*//; s/^shader-prep: /fixtures: /'
node "$root/tools/shader-prep.mjs" "$cache"/*.ezShaderStage --out "$out/ez-shaders" 2>> "$out/prep.log" > "$out/prep-ez.txt" || { cat "$out/prep-ez.txt" "$out/prep.log" | tail -8; exit 1; }
sed 's/ -> .*//; s/^shader-prep: /ezEngine: /' "$out/prep-ez.txt"
grep -q '234 DXBC shaders (16 compute, 2 geometry, 160 pixel, 56 vertex), 185 different: 183 translated now, 2 not translatable, 0 failed' "$out/prep-ez.txt" || { echo "ezEngine's cache: not the counts expected (234 shaders, 183 translated, 2 geometry shaders not)"; exit 1; }
# 3. in Chrome
command -v "${CHROME:-google-chrome}" > /dev/null || { echo "no Chrome (CHROME): pipelines and cs_ops not checked"; exit 0; }
digest=$(node -e "process.stdout.write(require('fs').readFileSync('$out/cs_ops.dxbc').subarray(4, 20).toString('hex'))")
node "$root/tools/dxbc-wgsl/webgpu-check.mjs" "$out/shaders" --run "$digest" "$root/fixtures/dxbc/cs_ops.expected" | sed 's/^webgpu: /fixtures in Chrome: /'
node "$root/tools/dxbc-wgsl/webgpu-check.mjs" "$out/ez-shaders" | sed 's/^webgpu: /ezEngine in Chrome: /'
