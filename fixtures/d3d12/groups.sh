#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/d3d12/groups.sh: writes groups.h, groups.hlsl's shaders compiled (made once; the tests need no compiler). DXC: Microsoft's dxc
set -euo pipefail; cd "$(dirname "$0")"; me=$(basename "$0"); DXC=${DXC:-$HOME/tools/dxc-linux/bin/dxc}; t=$(mktemp -d); trap 'rm -r "$t"' EXIT
{ echo "// $(sed -n '2s/^# //p' "$me")"; echo '// @generated from groups.hlsl by groups.sh (dxc 1.9). Do not edit.'
  for e in cs_args cs_count; do
    LD_LIBRARY_PATH=$(dirname "$DXC")/../lib "$DXC" -T cs_6_0 -E $e -O3 -Qstrip_debug -Qstrip_reflect groups.hlsl -Fo "$t/$e" >&2
    echo "static const unsigned char $e[$(stat -c %s "$t/$e")] = {"; od -An -v -tu1 -w32 "$t/$e" | sed 's/^ *//; s/  */,/g; s/$/,/'; echo '};'
  done; } > groups.h
