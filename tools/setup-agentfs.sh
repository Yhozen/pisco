#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# setup-agentfs.sh: what an app's state file needs in Node (web/state-node.mjs, web/state.mjs), outside the
# repository, in out/npm: the AgentFS SDK (agentfs-sdk 0.6.4, MIT) and the engine it runs on, Turso's
# @tursodatabase/database (MIT), which npm installs with it.
# With `cli` (tools/setup-agentfs.sh cli): AgentFS's own command, `agentfs fs <file> ls|cat|write`, built from its
# source at a pinned commit into out/tools/agentfs (its release binaries need glibc 2.35; a build here needs Rust's
# stable toolchain, about 10 minutes on 2 cores; JOBS sets how many). tests/p9.sh reads the guest's files with it, or
# with the SDK when it is not built.
# With `page` (tools/setup-agentfs.sh page): the same for the page (web/browser/state.js, &state=): one module of the
# SDK on Turso's wasm build (@tursodatabase/database-wasm, MIT; OPFS underneath), bundled by esbuild into
# out/npm/agentfs-browser.js. tools/serve.mjs serves out/npm below /npm/; tools/web-export.mjs --state copies it.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
if [ "${1:-}" = cli ]; then
  src=$root/out/build/agentfs; commit=0a014eb
  [ -d "$src/.git" ] || git clone -q https://github.com/tursodatabase/agentfs "$src"
  git -C "$src" checkout -q "$commit"
  # (its crates are not in a workspace: one of their own, so that cargo does not take this repository's for theirs)
  for m in cli sdk/rust; do grep -q '^\[workspace\]' "$src/$m/Cargo.toml" || printf '\n[workspace]\n' >> "$src/$m/Cargo.toml"; done
  (cd "$src/cli" && RUSTUP_TOOLCHAIN=stable cargo build --release --no-default-features -j "${JOBS:-2}")
  mkdir -p "$root/out/tools"; cp "$src/cli/target/release/agentfs" "$root/out/tools/agentfs"
  echo "out/tools/agentfs: $("$root/out/tools/agentfs" --version)"; exit 0
fi
out=$root/out/npm; mkdir -p "$out"; cd "$out"
[ -f package.json ] || echo '{ "name": "pisco-agentfs", "private": true, "type": "module" }' > package.json
npm install --no-audit --no-fund --silent agentfs-sdk@0.6.4
if [ "${1:-}" = page ]; then
  npm install --no-audit --no-fund --silent @tursodatabase/database-wasm@0.8.4 esbuild@0.25.12
  printf "export { AgentFS } from 'agentfs-sdk';\nexport { connect } from '@tursodatabase/database-wasm/bundle';\n" > entry-browser.js
  node_modules/.bin/esbuild entry-browser.js --bundle --format=esm --platform=browser --conditions=browser --outfile=agentfs-browser.js --log-level=warning
  echo "out/npm/agentfs-browser.js: $(du -h agentfs-browser.js | cut -f1) (agentfs-sdk 0.6.4, @tursodatabase/database-wasm $(node -p "require('./node_modules/@tursodatabase/database-wasm/package.json').version"))"; exit 0
fi
echo "out/npm: agentfs-sdk $(node -p "require('./node_modules/agentfs-sdk/package.json').version"), @tursodatabase/database $(node -p "require('./node_modules/@tursodatabase/database/package.json').version")"
