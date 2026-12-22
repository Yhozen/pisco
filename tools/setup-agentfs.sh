#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# setup-agentfs.sh: what an app's state file needs in Node (web/state-node.mjs, web/state.mjs), outside the
# repository, in out/npm: the AgentFS SDK (agentfs-sdk 0.6.4, MIT) and the engine it runs on, Turso's
# @tursodatabase/database (MIT), which npm installs with it.
# With `page` (tools/setup-agentfs.sh page): what the page needs (web/browser/state.js, &state=): one module of the
# SDK on Turso's wasm build (@tursodatabase/database-wasm, MIT; OPFS underneath), bundled by esbuild into
# out/npm/agentfs-browser.js. tools/serve.mjs serves out/npm below /npm/; tools/web-export.mjs --state copies it.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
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
