#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/build-expo-counter.sh: the Expo counter (fixtures/expo-counter: a number and a button that adds one to it) as
# its Android build ships it, into out/expo-counter/root/assets/ (docs/react-native.md):
#   index.android.bundle   its JavaScript, React Native's and Expo's, compiled by Hermes (`expo export --platform android`)
#   app.config             its public config (`expo config --type public`), which expo-constants reads
# recipes/expo-counter builds its image from that folder. Needs Node and npm: Expo, React Native and their tools come
# from npm by the fixture's package-lock.json, into out/expo-counter/src (about 200 MB, kept between runs).
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); out=$root/out/expo-counter; src=$out/src
mkdir -p "$src"
for f in App.tsx index.ts app.json package.json package-lock.json tsconfig.json; do cp "$root/fixtures/expo-counter/$f" "$src/"; done
# npm's packages again only when the lock changed
if ! cmp -s "$src/package-lock.json" "$src/node_modules/.lock-of-build" 2> /dev/null; then
  (cd "$src" && npm ci --no-audit --no-fund --loglevel=error) && cp "$src/package-lock.json" "$src/node_modules/.lock-of-build"
fi
rm -rf "$src/dist"
(cd "$src" && npx expo export --platform android --output-dir dist > "$out/export.log" 2>&1) || { tail -20 "$out/export.log"; exit 1; }
(cd "$src" && npx expo config --type public --json > "$out/app.config.json" 2> "$out/config.log") || { cat "$out/config.log"; exit 1; }
hbc=$(find "$src/dist/_expo/static/js/android" -name '*.hbc' | head -1)
[ -n "$hbc" ] || { echo "expo export wrote no Hermes bytecode (dist/_expo/static/js/android/*.hbc)"; exit 1; }
rm -rf "$out/root"; mkdir -p "$out/root/assets"
cp "$hbc" "$out/root/assets/index.android.bundle"
node -e 'process.stdout.write(JSON.stringify(JSON.parse(require("fs").readFileSync(process.argv[1], "utf8"))))' "$out/app.config.json" > "$out/root/assets/app.config"
echo "out/expo-counter/root: $(wc -c < "$out/root/assets/index.android.bundle") bytes of bytecode, its config $(wc -c < "$out/root/assets/app.config") bytes"
