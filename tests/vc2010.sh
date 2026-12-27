#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/vc2010.sh: a cab step's reading of Microsoft's Visual C++ 2010 redistributable
# (docs/spec/recipe.md#a-setup-program-of-2010), by pisco's own code (the ignored unit test
# installers::burn_tests::burn_bundle): the C and C++ runtime out of the real program, each DLL of the size and sha256
# cabextract gives for it. `can`: why it cannot run (no such file, or another year's, which has the same name), else
# nothing.
#   VC2010  vcredist_x86.exe, 10.0.40219.325 (default ~/Downloads/vcredist_x86.exe; from https://download.microsoft.com/
#           download/1/6/5/165255E7-1014-4D0A-B094-B6A430A6BFFC/vcredist_x86.exe)
set -euo pipefail
cd "$(dirname "$0")/.."
setup=${VC2010:-$HOME/Downloads/vcredist_x86.exe}
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
why() {
  [ -f "$setup" ] || { echo "no vcredist_x86.exe at VC2010=$setup"; return; }
  [ "$(sha "$setup")" = 99dce3c841cc6028560830f7866c9ce2928c98cf3256892ef8e6cf755147b0d8 ] || echo "VC2010=$setup is not that of 2010 (10.0.40219.325)"
}
w=$(why)
if [ "${1:-}" = can ]; then [ -z "$w" ] || { echo "$w"; exit 1; }; exit 0; fi
[ -z "$w" ] || { echo "vc2010: $w"; exit 1; }
setup=$(realpath "$setup")
dir=$(mktemp -d "${TMPDIR:-/tmp}/pisco-vc2010.XXXXXX"); trap 'rm -rf "$dir"' EXIT
PISCO_BURN_PC=windows-x86 PISCO_BURN=$setup PISCO_BURN_FILES=msvcr100.dll,msvcp100.dll PISCO_BURN_OUT=$dir/out \
  cargo test --release -p pisco --bin pisco -- --ignored --exact installers::burn_tests::burn_bundle > "$dir/log" 2>&1 || { tail -5 "$dir/log"; echo "vc2010: the cab step failed"; exit 1; }
while read -r name size want; do
  [ "$(wc -c < "$dir/out/$name" | tr -d ' ') $(sha "$dir/out/$name")" = "$size $want" ] || { echo "vc2010: $name is not the file cabextract gives"; exit 1; }
done <<'LIST'
msvcr100.dll 773968 60c06e0fa4449314da3a0a87c1a9d9577df99226f943637e06f61188e5862efa
msvcp100.dll 421200 d769fafa2b3232de9fa7153212ba287f68e745257f1c00fafb511e7a02de7adf
LIST
echo "vc2010: msvcr100.dll and msvcp100.dll out of vcredist_x86.exe, as cabextract gives them"
