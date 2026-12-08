#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/build-host.sh <out file> [<os-cpu>]: the experimental run host (docs/images.md#the-experimental-bun-host):
# web/run-node.mjs and what it imports, compiled by `bun build --compile` into one program that needs no Node. A kit
# made with it (pisco kit --host <file>) has it as bin/pisco-host, and `pisco run` uses it.
#   <os-cpu>: x86_64-linux, arm64-linux, x86_64-macos, arm64-macos (default: this machine). Every one is built on
#   any machine: the Bun that builds is this machine's, the Bun the host is made of is the target's, both from
#   packaging/toolchain.lock (tools/setup-toolchain.sh bun, or bun-all for the four)
# Beside it, <out file>.LICENSE.md: Bun's notice (JavaScriptCore is LGPL-2, statically linked), which pisco kit --host
# puts in the kit with it. The host ignores .env and bunfig.toml where it is run.
# Environment: TOOLS (default ~/tools); BUN (the Bun that builds, instead of the lock's); BUN_RUNTIME (the Bun the host
# is made of, instead of the lock's: one built with a changed JavaScriptCore, as its LGPL allows)
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); T=${TOOLS:-$HOME/tools}
[ $# -ge 1 ] || { echo "usage: tools/build-host.sh <out file> [x86_64-linux | arm64-linux | x86_64-macos | arm64-macos]" >&2; exit 2; }
out=$1
case "$(uname -s)-$(uname -m)" in Darwin-arm64) host=arm64-macos ;; Darwin-*) host=x86_64-macos ;; *-aarch64|*-arm64) host=arm64-linux ;; *) host=x86_64-linux ;; esac
to=${2:-$host}
case $to in
  x86_64-linux) target=bun-linux-x64-baseline ;; arm64-linux) target=bun-linux-arm64 ;;
  x86_64-macos) target=bun-darwin-x64-baseline ;; arm64-macos) target=bun-darwin-arm64 ;;
  *) echo "tools/build-host.sh: $to: not a machine a release is for" >&2; exit 2 ;;
esac
v=$(awk '$0 == "[bun]" {on = 1; next} /^\[/ {on = 0} on && $1 == "version" {gsub(/"/, "", $3); print $3}' "$root/packaging/toolchain.lock")
bun=${BUN:-$T/bun-$v-$host/bun}; made_of=${BUN_RUNTIME:-$T/bun-$v-$to/bun}; notice=$T/bun-$v-LICENSE.md
[ -x "$bun" ] || { echo "tools/build-host.sh: no Bun $v in $bun (tools/setup-toolchain.sh bun)" >&2; exit 1; }
[ -x "$made_of" ] || { echo "tools/build-host.sh: no Bun $v for $to in $made_of (tools/setup-toolchain.sh bun-all)" >&2; exit 1; }
[ -f "$notice" ] || { echo "tools/build-host.sh: no $notice, Bun's licence notice (tools/setup-toolchain.sh bun)" >&2; exit 1; }
mkdir -p "$(dirname "$out")"; out=$(cd "$(dirname "$out")" && pwd)/$(basename "$out")
# (in the repository's folder, so that no package.json or bunfig.toml of a folder above is read)
cd "$root"
"$bun" build --compile --target="$target" --compile-executable-path="$made_of" \
  --no-compile-autoload-dotenv --no-compile-autoload-bunfig \
  web/run-node.mjs --outfile "$out" > /dev/null
cp "$notice" "$out.LICENSE.md"
echo "$out: the run host for $to (Bun $v, $(($(wc -c < "$out") / 1000000)) MB)"
