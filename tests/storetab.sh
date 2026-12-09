#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/storetab.sh: the store's build in a tab end to end (docs/building-in-the-page.md), in headless Chrome, over a
# site made here as a release publishes one:
#   - out/storetab/site: the builder's bundle for hello32 (tools/builder-bundle.sh, clang-wasm) with the pages
#     (tools/web-export.mjs: /play/<v>/ and /play/<v>/builder/), and the catalogue (tools/catalogue.mjs --builder,
#     no listed sources) in which hello32, the tests' fixture, is an app a person brings the file of, `in_tab`, with
#     its hello.exe's sha256; the file at /files/e2e/hello.exe. Served by tools/serve.mjs
#   - the store's pages from cloud/apps/store's development server, with PISCO_SITE that site
#   - tools/store-tab-chrome.mjs: the file dropped on /check, "Build it in this tab (experiment)", "Build it here",
#     built, /library lists it, played from OPFS: its 7 checks pass (`pisco exit 0`)
# Needs cloud/'s packages (pnpm install in cloud/), Chrome (CHROME), and clang-wasm (tools/setup-toolchain.sh
# clang-wasm); skipped without the first two. About 2 minutes.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
T=out/storetab; site=$T/site
hello=fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe
command -v "${CHROME:-google-chrome}" > /dev/null || { echo "skipped: no Chrome"; exit 0; }
[ -d cloud/node_modules/.pnpm ] && [ -d cloud/apps/store/node_modules ] || { echo "skipped: no cloud/node_modules (pnpm install in cloud/)"; exit 0; }
[ -f "$hello" ] || (cd fixtures/hello && cargo build -q --release --target i686-pc-windows-msvc) || exit 1
tools/setup-toolchain.sh clang-wasm > /dev/null || exit 1
rm -rf "$T"; mkdir -p "$site/files/e2e"
tools/builder-bundle.sh "$site" hello32 > /dev/null || exit 1
node tools/web-export.mjs "$site" > /dev/null || exit 1
: > "$T/sources.toml"
node tools/catalogue.mjs --out "$site/catalogue" --sources "$T/sources.toml" --builder "$site" > /dev/null || exit 1
cp "$hello" "$site/files/e2e/hello.exe"
node --input-type=module - "$site/catalogue/index.json" "$(sha256sum "$hello" | cut -d' ' -f1)" <<'EOF' || exit 1
// hello32 as an app whose file a person brings, built in the tab: what the store needs of it
import fs from 'node:fs';
const [file, sha] = process.argv.slice(2), c = JSON.parse(fs.readFileSync(file, 'utf8'));
const a = c.apps.find((x) => x.name === 'hello32');
if (!a || !c.builder) { console.error(`the catalogue has ${a ? 'no builder' : 'no hello32'}`); process.exit(1); }
// (a program, not a test: the store lists no test's file on /check)
Object.assign(a, { needs: 'yours', image: null, in_tab: true, type: 'program', title: a.title ?? 'hello, 32-bit' });
a.inputs = [{ ...a.inputs[0], file: 'hello.exe', how: 'yours', sha256: [sha] }];
fs.writeFileSync(file, JSON.stringify(c));
EOF
port=$((7300 + RANDOM % 200)); store=$((port + 300))
node tools/serve.mjs $port "$site" > "$T/serve.log" 2>&1 & sv=$!
# (a process group of its own: pnpm, vp and Vite's workers end together)
PISCO_SITE=http://127.0.0.1:$port setsid bash -c "cd cloud/apps/store && exec pnpm exec vp dev --port $store --strictPort --host 127.0.0.1" > "$T/store.log" 2>&1 & st=$!
# (pnpm starts Vite in a group of its own: the one listening on the port is ended too)
end() { local l; l=$(ss -ltnp "sport = :$store" 2> /dev/null | grep -o 'pid=[0-9]*' | cut -d= -f2 | head -1)
  [ -n "$l" ] && kill -- -"$(ps -o pgid= -p "$l" | tr -d ' ')" 2> /dev/null; kill $sv 2> /dev/null; kill -- -$st 2> /dev/null; }
trap end EXIT
for i in $(seq 120); do curl -sf -o /dev/null "http://127.0.0.1:$store/check" && break; sleep 0.5; done
CDP_PORT=$((store + 300)) node tools/store-tab-chrome.mjs "http://127.0.0.1:$store" hello32 "$site/files/e2e/hello.exe" > "$T/run.log" 2>&1; s=$?
grep -v '^PLAY' "$T/run.log"
[ $s -eq 0 ] && grep -q '^PLAY pisco exit 0' "$T/run.log" || { echo "the store's build in a tab failed (see $T/run.log, $T/store.log)"; exit 1; }
