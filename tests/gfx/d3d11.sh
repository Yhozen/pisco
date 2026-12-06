#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gfx/d3d11.sh: the Direct3D 11 fixtures (fixtures/d3d11: triangle, cube, rtt, compute), built with their
# shaders compiled by Microsoft's d3dcompiler_47.dll under Wine (fixtures/d3d11/build.sh), then run under Wine (the
# oracle: Direct3D 11 on wined3d and llvmpipe) with --save: what they print, the checksums of their last frames and
# the compute shader's numbers included, must be fixtures/d3d11/expected.txt, and their pictures go to
# out/oracle/d3d11/<name>.png. D3D11_RECORD=1 records expected.txt again.
# Environment: D3DCOMPILER (see build.sh), ORACLE_DISPLAY (default :81).
set -uo pipefail
root=$(cd "$(dirname "$0")/../.." && pwd); cd "$root"
d=out/d3d11; o=out/oracle/d3d11; fail=0
fixtures/d3d11/build.sh $d > $d.build.log 2>&1 || { echo "the fixtures did not build ($d.build.log)"; exit 1; }
export ORACLE_DISPLAY=${ORACLE_DISPLAY:-:81} ORACLE_SOUND=0 ORACLE_RUN=$root/$d/oracle
mkdir -p $o
(cd $d/game && for p in triangle cube rtt compute; do timeout 120 "$root/tools/oracle-wine/oracle.sh" run d3d11 $p.exe --save; done) > $o/got.txt 2>&1
mv $d/game/*.png $o/ 2>/dev/null
if [ "${D3D11_RECORD:-0}" = 1 ]; then cp $o/got.txt fixtures/d3d11/expected.txt; echo "recorded fixtures/d3d11/expected.txt"; fi
if cmp -s $o/got.txt fixtures/d3d11/expected.txt; then echo "Wine: the four fixtures print fixtures/d3d11/expected.txt ($(grep -c checksum $o/got.txt) frames' checksums, 64 items); pictures in $o"
else echo "Wine: differs from fixtures/d3d11/expected.txt (< now, > recorded):"; diff $o/got.txt fixtures/d3d11/expected.txt | head -8; fail=1; fi
[ $fail = 0 ] && echo PASS || echo FAIL; exit $fail
