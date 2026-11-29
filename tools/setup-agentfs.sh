#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# setup-agentfs.sh: what a machine's state file needs (web/state.mjs, docs/linux.md#snapshots), outside the repository,
# in out/npm: the AgentFS SDK (agentfs-sdk, MIT) and Turso's engine for Node (@tursodatabase/database and, for Turso's
# cloud, @tursodatabase/sync: MIT), and for
# the page one module of both on Turso's wasm build, OPFS underneath (out/npm/agentfs-browser.js; with its sync
# build, for Turso's cloud: agentfs-sync-browser.js), served by tools/serve.mjs below /npm/; and the QR code encoder
# the page draws a share link with (qrcode-generator, MIT: out/npm/qrcode-browser.js).
# With `cli` (tools/setup-agentfs.sh cli): AgentFS's own command, `agentfs fs <file> ls|cat`, built from its source at
# a pinned commit into out/tools/agentfs (its release binaries need glibc 2.35; a build here needs Rust's stable
# toolchain, about 10 minutes on 2 cores; JOBS sets how many).
set -euo pipefail
if [ "${1:-}" = cli ]; then
  root=$(cd "$(dirname "$0")/.." && pwd); src=$root/out/build/agentfs; commit=0a014eb
  [ -d "$src/.git" ] || git clone -q https://github.com/tursodatabase/agentfs "$src"
  git -C "$src" checkout -q "$commit"
  # (its crates are not in a workspace: one of their own, so that cargo does not take this repository's for theirs)
  for m in cli sdk/rust; do grep -q '^\[workspace\]' "$src/$m/Cargo.toml" || printf '\n[workspace]\n' >> "$src/$m/Cargo.toml"; done
  (cd "$src/cli" && RUSTUP_TOOLCHAIN=stable cargo build --release --no-default-features -j "${JOBS:-2}")
  mkdir -p "$root/out/tools"; cp "$src/cli/target/release/agentfs" "$root/out/tools/agentfs"
  echo "out/tools/agentfs: $("$root/out/tools/agentfs" --version)"; exit 0
fi
root=$(cd "$(dirname "$0")/.." && pwd); out=$root/out/npm; mkdir -p "$out"; cd "$out"
[ -f package.json ] || echo '{ "name": "pisco-agentfs", "private": true, "type": "module" }' > package.json
npm install --no-audit --no-fund --silent agentfs-sdk@0.6.4 @tursodatabase/database-wasm@0.8.4 @tursodatabase/sync@0.8.4 @tursodatabase/sync-wasm@0.8.4 qrcode-generator@2.0.4 esbuild@0.25.12
printf "export { AgentFS } from 'agentfs-sdk';\nexport { connect } from '@tursodatabase/database-wasm/bundle';\n" > entry-browser.js
printf "export { AgentFS } from 'agentfs-sdk';\nexport { connect } from '@tursodatabase/sync-wasm/bundle';\n" > entry-sync.js
printf "export { qrcode } from 'qrcode-generator';\n" > entry-qr.js
for e in browser sync; do
  out_js=$([ $e = browser ] && echo agentfs-browser.js || echo agentfs-sync-browser.js)
  node_modules/.bin/esbuild entry-$e.js --bundle --format=esm --platform=browser --conditions=browser --outfile=$out_js --log-level=warning
done
node_modules/.bin/esbuild entry-qr.js --bundle --format=esm --platform=browser --minify --outfile=qrcode-browser.js --log-level=warning \
  --banner:js='/* qrcode-generator 2.0.4: Copyright (c) 2009 Kazuhiko Arase, MIT licence (https://github.com/kazuhikoarase/qrcode-generator). "QR Code" is a registered trademark of DENSO WAVE INCORPORATED */'
echo "out/npm: agentfs-sdk $(node -p "require('./node_modules/agentfs-sdk/package.json').version"), the page's bundle $(du -h agentfs-browser.js | cut -f1)"
