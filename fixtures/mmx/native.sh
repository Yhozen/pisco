#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# fixtures/mmx/native.sh: what mmx.c prints on this computer's own x86 CPU, built as a Linux program (its SSSE3 lines in
# expected.txt are from here; the CPU must have SSSE3): fixtures/mmx/native.sh | diff - fixtures/mmx/expected.txt
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); t=$(mktemp -d); trap 'rm -rf "$t"' EXIT
grep -qw ssse3 /proc/cpuinfo || { echo "native.sh: this CPU has no SSSE3" >&2; exit 1; }
"${CC:-cc}" -O1 "$here/mmx.c" -o "$t/mmx"; "$t/mmx"
