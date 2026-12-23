#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/web.sh [image dir...]: an image over HTTP (docs/spec/image.md#an-image-over-http).
#   1. tools/web-export.mjs writes the same tree, byte for byte, twice from the same images (in another order)
#   2. each image runs in headless Chrome from that tree, served as plain files (tools/serve.mjs knows nothing of
#      images there), and prints what it prints from its own folder (its drive below /c/); one that draws (Doom)
#      must present a frame that is not one colour
#   3. with doom and a program among them (cowsay, else fastfetch): tests/player.mjs, the player embedded in a page
#      and driven through every state (docs/player.md)
# The images: the arguments, or WEB_IMAGES, or those of hello32, linux-hello, fastfetch, cowsay and doom that
# `pisco pull ghcr.io/yhozen/pisco/<app>:<version>` put in the store (PISCO_HOME, default ~/.pisco). Skipped without.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
store=${PISCO_HOME:-$HOME/.pisco}/apps
images=("$@"); [ ${#images[@]} = 0 ] && read -ra images <<< "${WEB_IMAGES:-}"
if [ ${#images[@]} = 0 ]; then for a in hello32 linux-hello fastfetch cowsay doom; do [ -f "$store/$a/index.json" ] && images+=("$store/$a"); done; fi
[ ${#images[@]} = 0 ] && { echo "no images (pisco pull ghcr.io/yhozen/pisco/linux-hello:<version>, or WEB_IMAGES)"; exit 0; }
T=out/web-test; rm -rf $T; mkdir -p $T; fail=0
# 1. the same bytes twice
node tools/web-export.mjs $T/a "${images[@]}" > $T/export.log || { echo "web-export failed ($T/export.log)"; exit 1; }
rev=(); for ((i=${#images[@]}-1; i>=0; i--)); do rev+=("${images[i]}"); done
node tools/web-export.mjs $T/b "${rev[@]}" > /dev/null || { echo "web-export failed again"; exit 1; }
diff -r $T/a $T/b > $T/export.diff || { echo "two exports differ ($T/export.diff)"; fail=1; }
echo "exported twice, the same bytes: $(find $T/a -type f | wc -l) files, $(du -sh $T/a | cut -f1)"
rm -rf $T/b
# tools/serve.mjs answers a Range of a file on an image's drive (below /files/<n>/c/: a machine's disk is read so)
port=$((20000 + RANDOM % 20000)); node tools/serve.mjs $port web "${images[0]}" > $T/serve.log 2>&1 & srv=$!
f=$(node --input-type=module -e '
  import { openImageDir } from "./web/image.mjs"; import fs from "node:fs";
  const { drive } = await openImageDir(process.argv[1], { wasm: false });
  const [p] = [...drive.nodes.entries()].find(([, n]) => !n.dir && n.size >= 20);
  fs.writeFileSync(process.argv[2], drive.read(p, 10, 10)); console.log(p);' "${images[0]}" $T/range.want)
for _ in $(seq 50); do curl -s -o /dev/null "http://127.0.0.1:$port/" && break; sleep 0.1; done
curl -s -D $T/range.h -H 'Range: bytes=10-19' -o $T/range.bin "http://127.0.0.1:$port/files/0/c/$f"; kill $srv
if grep -q "^HTTP/1.1 206" $T/range.h && cmp -s $T/range.bin $T/range.want; then echo "a Range of $f on the drive: its bytes"
else echo "no Range of $f on the drive: $(head -1 $T/range.h)"; fail=1; fi
# 2. each image from the tree, against the same image from its folder
names=()
for img in "${images[@]}"; do
  app=$(node -e 'const c=JSON.parse(require("fs").readFileSync(process.argv[1]+"/index.json"));console.log(c.manifests[0].annotations["org.opencontainers.image.ref.name"])' "$img")
  names+=("$app")
  case $app in
    doom) PAGE=probe=5 DURATION=25 TIMEOUT=60 node tools/run-chrome.mjs $T/a doom > $T/doom.txt 2>&1
          p=$(grep -o 'probe frame 5: .*' $T/doom.txt)
          if [[ $p =~ differ\ ([0-9]+) ]] && [ "${BASH_REMATCH[1]}" -gt 1000 ]; then echo "doom: from the tree, $p"; else echo "doom: no picture from the tree ($T/doom.txt)"; fail=1; fi
          continue ;;
    cowsay) args=(moo from the tree) ;;
    *) args=() ;;
  esac
  SW_CLOCK=16667 TIMEOUT=200 node tools/run-chrome.mjs "$img" ${args[@]+"${args[@]}"} 2>&1 | grep -v '^image: ' > $T/$app-folder.txt
  SW_CLOCK=16667 TIMEOUT=200 node tools/run-chrome.mjs $T/a "$app" ${args[@]+"${args[@]}"} 2>&1 | grep -v '^image: ' > $T/$app-tree.txt
  if [ -s $T/$app-tree.txt ] && cmp -s $T/$app-folder.txt $T/$app-tree.txt; then echo "$app: from the tree as from its folder ($(wc -l < $T/$app-tree.txt) lines)"
  else echo "$app: from the tree, something else (< folder, > tree):"; diff $T/$app-folder.txt $T/$app-tree.txt | head -6; fail=1; fi
done
# 3. the player, embedded
draw=""; text=""
for n in "${names[@]}"; do case $n in doom) draw=doom ;; cowsay) text=cowsay ;; fastfetch) [ -z "$text" ] && text=fastfetch ;; esac; done
if [ -n "$draw" ] && [ -n "$text" ]; then
  if node tests/player.mjs $T/a $draw $text > $T/player.txt 2>&1; then echo "the player: $(grep -c '^ok' $T/player.txt) checks ($(grep -o 'doom: first picture [0-9]* ms' $T/player.txt | head -1) after the click)"
  else echo "the player: $(grep -c '^FAIL' $T/player.txt) failed ($T/player.txt):"; grep '^FAIL' $T/player.txt | head -5; fail=1; fi
else echo "the player: not checked (it needs doom and cowsay or fastfetch among the images)"; fi
exit $fail
