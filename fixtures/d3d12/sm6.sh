#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d12/sm6.sh: writes sm6.h, sm6.hlsl's shaders compiled (made once; the tests need no compiler). DXC: Microsoft's dxc
set -euo pipefail; cd "$(dirname "$0")"; me=$(basename "$0"); DXC=${DXC:-$HOME/tools/dxc-linux/bin/dxc}; t=$(mktemp -d); trap 'rm -r "$t"' EXIT
{ echo "// $(sed -n '2s/^# //p' "$me")"; echo '// @generated from sm6.hlsl by sm6.sh (dxc 1.9). Do not edit.'
  for e in cs_fill cs_sum cs_twice vs_all ps_small vs_corner gs_slices ps_colour; do
    LD_LIBRARY_PATH=$(dirname "$DXC")/../lib "$DXC" -T ${e%%_*}_6_0 -E $e -O3 -Qstrip_debug -Qstrip_reflect sm6.hlsl -Fo "$t/$e" >&2
    echo "static const unsigned char $e[$(stat -c %s "$t/$e")] = {"; od -An -v -tu1 -w32 "$t/$e" | sed 's/^ *//; s/  */,/g; s/$/,/'; echo '};'
  done; } > sm6.h
