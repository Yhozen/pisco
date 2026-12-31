#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/store.sh: the store (docs/images.md#the-store, docs/spec/distribution.md), in a PISCO_HOME of its own.
#   1. `pisco install hello32` (an official recipe, by its name) from another folder, then `pisco run hello32` there:
#      it prints what hello prints
#      `pisco open hello32 --no-browser`, with no Node on the PATH, serves the player and the installed app as
#      docs/spec/image.md's tree (/play/, /images/, /files/sha256/: a file by its sha256, a Range of it), and prints the address
#   2. a second app FROM the same base (the recipe copied under another name) shares the base's layer: one blob
#   3. `pisco remove` of one keeps what the other uses, and frees the rest; installing again replaces, and leaves
#      the app's saves alone
#   4. a third party's recipe from a git repository: by <url>#app, by @ns/app (pisco source add) and by owner/repo/app
#      (GitHub's place stood in for by PISCO_GITHUB), the user's file given with --input and checked by its sha256;
#      the image records the commit. Refused: a third party's recipe with built_by, with an input outside its folder,
#      or in a folder that is not its name; and the input when its sha256 is not the recipe's
#   5. inputs: installed again, the third party's app needs no --input (the store's inputs keep it by sha256); an
#      input with a url is fetched from a web server on this machine (tests/files.mjs), checked, and kept; one whose
#      url gives other bytes is refused and nothing of it kept. Without a terminal and without --yes nothing is
#      fetched; a list of urls whose first is dead falls to the second; a server that says another size than the
#      recipe's is refused before the body (no GET); a dead link says so and prints the input's where
#  5b. PISCO on this computer (pisco serve, docs/spec/local.md): its version answered, the launcher's pages at /launcher/
#      (a file, an address with no file, nothing outside its folder); the store's pages (a stand-in folder,
#      PISCO_STORE_PAGES) at the addresses that are not pisco's own, as the site's Worker maps them, a page not there
#      its 404.html, and without them / as before; /catalogue/index.json, and a picture of /media/ fetched from the
#      store's site once and kept; the store's origin's Private
#      Network Access preflight; refused without the token, from another origin, and for another host name. hello32
#      installed through the API, its events read to the end (JSON, the steps by name, done); the space it takes.
#      Another app, whose input comes slowly, cancelled midway: nothing of it is left, and installing it again works.
#      Stopped by Ctrl-C instead, what it left is removed by the next install. Then `pisco open` twice takes PISCO's one port both times, and with Chrome a file saved in the page of the first
#      run is found by the page of the second (tests/open-saves.mjs)
#   6. a registry (tests/registry.mjs, with bearer tokens as ghcr.io's): hello32, made only from this repository's
#      sources, pushed (not without credentials; a second push sends no blob), removed, pulled by tag and by digest
#      into the store, and run. An app made from the user's files is refused: its layers are local-only
#   7. permissions: a copy of hello32 whose recipe says [permissions] network = true: pisco install says so, and it runs
#   8. no checkout (docs/images.md#installing-pisco): a kit made from packaging/kit.toml (pisco kit), packed as a
#      release's archive and installed by packaging/install.sh into an empty PISCO_HOME outside the repository (an
#      archive whose sha256 is not SHA256SUMS' is refused). With SW_ROOT unset, its pisco, and a copy of the two
#      programs elsewhere, run --version and list, and build and run hello32 from a recipe folder: the image is the
#      one a checkout builds
#      pisco upgrade checks a release, leaves the active kit alone on a bad or older one, and switches to a
#      newer one with both the old kit and the user's files kept
#      A 32-bit app's stdcall sizes: without llvm-mingw and without a kit's tables, `pisco gen imports` stops
#      and says so (it used to give an empty table, and an app that stopped at its first call); the kit's have them
#   8c. a kit with no lifter, as the one for Windows: pisco serve says it builds none (`builds`), and pisco build and
#      pisco install refuse an app that has to be built before anything is fetched; an official image is asked of the
#      registry with no recipe read. pisco launcher where another version is serving: exit code 3, and --replace ends that one
#   9. the toolchain (packaging/toolchain.lock): with no WASI_SDK and an empty toolchain folder, the kit's build of
#      section 8 fetches wasi-sdk (the publisher's archive, served from this machine: tests/files.mjs) into
#      $PISCO_HOME/toolchain, checked by its sha256; the same archive with one byte changed is refused and not kept
#      the server fails twice first (a 503, a reset): tried again each time. A dead link (404) is asked once. A module
#      and its licence come from a server that fails once for each
#  10. install pulls or builds: with no checkout and an empty PISCO_HOME, `pisco install hello32` pulls the official
#      image (<images>/hello32:<version>: here the test registry) and fetches no toolchain; the official recipes are
#      a git repository at the tag v<version> (here one made by the test: PISCO_OFFICIAL_SOURCE), which `pisco
#      search` reads too. In the checkout, --pull pulls; --pull of an app made from other files is refused
#  11. listed sources: the kit's sources.toml lists @listed (section 4's repository), and with an empty PISCO_HOME
#      `pisco install @listed/hello-third` finds it with no `pisco source add`, as a third party's; the user's own
#      sources.toml wins over the listed one
#  12. the catalogue: node tools/catalogue.mjs makes index.json and index.html from the official recipes and a listed
#      source (every official recipe in it; hello32 ready to pull, tag fetched from its publisher, mohaa the user's own
#      file, each with its sha256 and where; a listed recipe that may not be installed is left out); with no checkout,
#      pisco search reads index.json (PISCO_CATALOGUE) and finds an official and a listed app
#  13. Steam ([input.steam], docs/spec/recipe.md#steam): a Steam of the test's own (PISCO_STEAM) with two libraries;
#      daggerfall's folder found in the second (by its appmanifest), the manifest that is not the recipe's said; then in a
#      depot Steam's console downloaded; with neither, refused, saying how to get it. With no checkout, pisco steam
#      --json finds it from the catalogue's apps. An input that a copy step places: the same said of it
# Needs hello's 32-bit build (tests/run.sh build).
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
P=$root/target/release/pisco; T=$root/out/store-test; fail=0
rm -rf $T; mkdir -p $T/elsewhere
export PISCO_HOME=$T/home
export PISCO_PORT=$((20000 + RANDOM % 12000))   # PISCO's one port on this computer (7472) is a port of the test's own here
cargo build -q --release -p pisco -p pisco-lifter || { echo "cargo build failed"; exit 1; }
[ -f fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe ] || { echo "skipped: hello's 32-bit build is not there (tests/run.sh build)"; exit 0; }
bad() { echo "FAIL: $*"; fail=1; }
blobs() { ls $PISCO_HOME/blobs/sha256 | sort; }

# 1. by name, from anywhere
(cd $T/elsewhere && $P install hello32 > $T/install.log 2>&1) || { cat $T/install.log; bad "pisco install hello32"; }
(cd $T/elsewhere && $P run hello32 > $T/run.txt 2>&1) || bad "pisco run hello32: $(tail -3 $T/run.txt)"
grep -q "PASS" $T/run.txt || bad "pisco run hello32 printed: $(head -3 $T/run.txt)"
[ -d $PISCO_HOME/saves/hello32 ] || bad "no saves/hello32"
grep -q "^hello32 .*official" <<< "$($P list)" || bad "pisco list: $($P list)"
$P inspect hello32 > /dev/null || bad "pisco inspect hello32"
# pisco open: the page and the installed image are served at the address it prints (no browser is started here), by
# pisco itself as docs/spec/image.md's tree, with no Node on the PATH
(cd $T/elsewhere && PATH=/nonexistent exec $P open hello32 --no-browser > $T/open.txt 2>&1) & opened=$!
for _ in $(seq 50); do grep -q "^hello32: http://127.0.0.1:" $T/open.txt 2> /dev/null && break; sleep 0.1; done
url=$(sed -n 's/^hello32: \(http:[^ ]*\)$/\1/p' $T/open.txt); O=${url%%/play/*}; v=$($P --version | sed -n 's/^pisco //p')
case $url in */play/$v/?app=hello32*) ;; *) bad "pisco open: not the player's address: $(cat $T/open.txt)" ;; esac
curl -s -D $T/open.h -o $T/open.html "$url"; grep -q "^HTTP/1.1 200" $T/open.h && grep -qi "^cross-origin-embedder-policy: require-corp" $T/open.h && grep -q "pisco-version\" content=\"$v\"" $T/open.html || bad "pisco open: the page is not served at the address it prints: $(cat $T/open.txt $T/open.h)"
curl -s "$O/images/hello32/$v/index.json" | grep -q '"org.pisco.source":"official"' || bad "pisco open: the installed image is not served beside the page"
curl -s "$O/images/hello32/$v/drive.json" > $T/drive.json
f=$(node -pe 'const e = JSON.parse(require("fs").readFileSync(process.argv[1])).entries.find((e) => e.type === "f" && e.size > 100); e.sha256 + " " + e.size' $T/drive.json)
[ "$(curl -s "$O/files/sha256/${f% *}" | sha256sum | cut -d' ' -f1)" = "${f% *}" ] || bad "pisco open: a file of the drive is not its sha256's bytes ($f)"
curl -s -D $T/range.h -H 'Range: bytes=10-19' -o $T/range.bin "$O/files/sha256/${f% *}"; grep -q "^HTTP/1.1 206" $T/range.h && [ "$(wc -c < $T/range.bin)" = 10 ] || bad "pisco open: no Range: $(head -3 $T/range.h)"
grep -q "public, max-age=31536000, immutable" $T/range.h || bad "pisco open: a file is not said to never change"
grep -qi "^etag: \"${f% *}\"" $T/range.h || bad "pisco open: a file's Range has no ETag, without which a browser does not keep it: $(cat $T/range.h)"
curl -s -D $T/range.h -H 'Range: bytes=10-19' -H 'If-Range: "another"' -o $T/range.bin "$O/files/sha256/${f% *}"; grep -q "^HTTP/1.1 200" $T/range.h && [ "$(wc -c < $T/range.bin)" = "${f#* }" ] || bad "pisco open: a Range of another body is answered with bytes of this one: $(head -3 $T/range.h)"
# the same bytes as tools/web-export.mjs writes for the same image: drive.json and the player's page
node tools/web-export.mjs $T/export $PISCO_HOME/apps/hello32 > /dev/null || bad "tools/web-export.mjs hello32"
cmp -s $T/drive.json $T/export/images/hello32/$v/drive.json || bad "pisco open: its drive.json is not tools/web-export.mjs's"
curl -s "$O/play/$v/" | cmp -s - $T/export/play/$v/index.html || bad "pisco open: its page is not tools/web-export.mjs's"
kill $opened 2> /dev/null; wait $opened 2> /dev/null

# 2. another app FROM base/windows-x86:1 shares its layer
mkdir -p $T/hello-again
sed -e 's/^name = "hello32"/name = "hello-again"/' -e "s|^file = \"../../|file = \"$root/|" recipes/hello32/recipe.toml > $T/hello-again/recipe.toml
$P install $T/hello-again > $T/install2.log 2>&1 || { cat $T/install2.log; bad "pisco install <dir>"; }
base_of() { node -e 'const fs=require("fs"),d=process.argv[1];const i=JSON.parse(fs.readFileSync(d+"/index.json"));const m=JSON.parse(fs.readFileSync(d+"/blobs/sha256/"+i.manifests[0].digest.slice(7)));console.log(m.layers.find(l=>l.annotations["org.pisco.layer.role"]==="base").digest.slice(7))' "$1"; }
b1=$(base_of $PISCO_HOME/apps/hello32); b2=$(base_of $PISCO_HOME/apps/hello-again)
[ "$b1" = "$b2" ] || bad "the two apps' base layers differ: $b1 $b2"
grep -q "^hello-again .*dir:" <<< "$($P list)" || bad "pisco list does not say where hello-again came from"

# 3. remove one: the base's layer stays for the other; remove both: nothing stays
echo kept > $PISCO_HOME/saves/hello32/note
before=$(blobs | wc -l)
$P remove hello-again > /dev/null || bad "pisco remove hello-again"
blobs | grep -q "$b1" || bad "the base's layer went with hello-again, and hello32 still uses it"
[ "$(blobs | wc -l)" -lt "$before" ] || bad "removing hello-again freed nothing"
$P run hello32 > /dev/null 2>&1 || bad "hello32 does not run after hello-again's removal"
(cd $T/elsewhere && $P install hello32 > /dev/null 2>&1) || bad "installing hello32 again"
[ -f $PISCO_HOME/saves/hello32/note ] || bad "installing again lost the app's saves"
$P remove hello32 > /dev/null || bad "pisco remove hello32"
[ -z "$(blobs)" ] || bad "blobs left with no app installed: $(blobs | wc -l)"
$P run hello32 > /dev/null 2>&1 && bad "pisco run of a removed app ran"

# 4. third parties: a git repository of recipes
exe=$root/fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe; sha=$(sha256sum $exe | cut -d' ' -f1)
repo=$T/gh/someone/recipes; mkdir -p $repo/recipes/hello-third
third() { sed -e "s/^name = \"hello32\"/name = \"$1\"/" -e 's|^file = .*|file = "hello.exe"|' -e "s|^built_by = .*|sha256 = \"$sha\"|" recipes/hello32/recipe.toml; }
third hello-third > $repo/recipes/hello-third/recipe.toml
mkdir -p $repo/recipes/scripted $repo/recipes/outside $repo/recipes/misnamed
sed 's/^name = "hello32"/name = "scripted"/' recipes/hello32/recipe.toml > $repo/recipes/scripted/recipe.toml
third outside | sed 's|^file = .*|file = "../../../../.ssh/id_rsa"|' > $repo/recipes/outside/recipe.toml
third hello-third > $repo/recipes/misnamed/recipe.toml
git -C $repo init -q && git -C $repo add -A && git -C $repo -c user.name=t -c user.email=t@t commit -qm recipes
commit=$(git -C $repo rev-parse HEAD)
$P install "file://$repo#hello-third" > $T/third.log 2>&1 && bad "a third party's recipe installed without the user's file"
grep -q "hello.exe" $T/third.log || bad "no input, and the message does not name it: $(tail -2 $T/third.log)"
$P install "file://$repo#hello-third" --input program=$root/fixtures/hello/target/x86_64-pc-windows-msvc/release/hello.exe > $T/third.log 2>&1 && bad "a file with another sha256 was taken"
$P install "file://$repo#hello-third" --input program=$exe > $T/third.log 2>&1 || { tail -3 $T/third.log; bad "pisco install <git url>#app"; }
grep -q "third party" $T/third.log || bad "installing a third party's recipe did not say so"
$P run hello-third > $T/run3.txt 2>&1; grep -q PASS $T/run3.txt || bad "pisco run hello-third: $(tail -3 $T/run3.txt)"
grep -q "$commit" $PISCO_HOME/apps/hello-third/index.json || bad "the image does not record the source's commit"
$P source add @someone "file://$repo" > /dev/null || bad "pisco source add"
grep -q "@someone/hello-third" <<< "$($P search hello)" || bad "pisco search does not find @someone/hello-third: $($P search hello)"
$P install @someone/hello-third --input program=$exe > /dev/null 2>&1 || bad "pisco install @ns/app"
PISCO_GITHUB=file://$T/gh $P install someone/recipes/hello-third --input program=$exe > /dev/null 2>&1 || bad "pisco install owner/repo/app"
for r in scripted:built_by outside:"plain file name" misnamed:"folder of its name"; do
  out=$($P install @someone/${r%%:*} --input program=$exe 2>&1) && bad "@someone/${r%%:*} installed, and must not be"
  echo "$out" | grep -q "${r#*:}" || bad "@someone/${r%%:*}: refused, but not for its ${r#*:}: $out"
done

# 5. inputs kept by sha256, and fetched from a url
$P install @someone/hello-third > $T/again.log 2>&1 || { tail -3 $T/again.log; bad "installing hello-third again needed its input"; }
grep -q "store's inputs" $T/again.log || bad "the second install did not take the input from the store's inputs"
mkdir -p $T/web; cp $exe $T/web/hello.exe; cp $exe $T/web/sized.exe; cp $root/fixtures/hello/target/x86_64-pc-windows-msvc/release/hello.exe $T/web/other.exe
node tests/files.mjs $T/web $T/port $T/web.log &
web=$!; for _ in $(seq 50); do [ -s $T/port ] && break; sleep 0.1; done; W=http://127.0.0.1:$(cat $T/port)
size=$(wc -c < $exe)
for n in fetched wrong-bytes listed sized dead; do mkdir -p $repo/recipes/$n; third $n > $repo/recipes/$n/recipe.toml; done
sed -i "s|^file = .*|&\nurl = \"$W/hello.exe\"|" $repo/recipes/fetched/recipe.toml
sed -i "s|^file = .*|&\nurl = \"$W/other.exe\"|" $repo/recipes/wrong-bytes/recipe.toml
sed -i "s|^file = .*|&\nurl = [\"$W/gone/hello.exe\", \"$W/hello.exe\"]\nsize = $size|" $repo/recipes/listed/recipe.toml
sed -i "s|^file = .*|&\nurl = \"$W/sized.exe\"\nsize = $((size + 1))|" $repo/recipes/sized/recipe.toml
sed -i "s|^file = .*|&\nurl = \"$W/gone/hello.exe\"\nwhere = \"the hello of this test\"|" $repo/recipes/dead/recipe.toml
git -C $repo add -A && git -C $repo -c user.name=t -c user.email=t@t commit -qm urls
rm -rf $PISCO_HOME/inputs
out=$($P install @someone/fetched 2>&1 < /dev/null) && bad "an input was fetched with no terminal to ask on and no --yes"
echo "$out" | grep -q "no terminal to ask on" || bad "no terminal and no --yes: refused, but not saying why: $out"
grep -qs "hello.exe" $T/web.log && bad "with no terminal and no --yes, the input was fetched anyway"
out=$($P install @someone/wrong-bytes --yes 2>&1) && bad "an input whose url gives other bytes was taken"
echo "$out" | grep -q "the recipe wants" || bad "wrong bytes refused, but not saying why: $out"
[ -z "$(ls -A $PISCO_HOME/inputs/sha256 2>/dev/null)" ] || bad "the wrong bytes were kept: $(ls -A $PISCO_HOME/inputs/sha256)"
out=$($P install @someone/sized --yes 2>&1) && bad "an input whose server says another size was taken"
echo "$out" | grep -q "the server says $size bytes, the recipe $((size + 1))" || bad "another size refused, but not saying why: $out"
grep -q "^HEAD /sized.exe" $T/web.log || bad "the size was not asked for first (no HEAD)"
grep -q "^GET /sized.exe" $T/web.log && bad "the body was downloaded although the server said another size"
out=$($P install @someone/dead --yes 2>&1) && bad "an input with a dead link was taken"
echo "$out" | grep -q "could not be fetched" && echo "$out" | grep -q "where: the hello of this test" || bad "a dead link: not saying so, or not where the input comes from: $out"
$P install @someone/listed --yes > $T/fetch.log 2>&1 || { tail -3 $T/fetch.log; bad "a list of urls whose first is dead"; }
grep -q "^HEAD /gone/hello.exe" $T/web.log && grep -q "^GET /hello.exe" $T/web.log || bad "the list of urls was not tried in order: $(cat $T/web.log)"
$P remove listed > /dev/null; rm -rf $PISCO_HOME/inputs
$P install @someone/fetched --yes > $T/fetch.log 2>&1 || { tail -3 $T/fetch.log; bad "an input with a url was not fetched"; }
[ -f $PISCO_HOME/inputs/sha256/$sha ] || bad "the fetched input is not kept by its sha256"
$P remove fetched > /dev/null

# 5b. PISCO on this computer (docs/spec/local.md): pisco serve, on a port of the test's own (PISCO_PORT)
mkdir -p $repo/recipes/slow; third slow | sed "s|^file = .*|&\nurl = \"$W/slow/hello.exe\"|" > $repo/recipes/slow/recipe.toml
git -C $repo add -A && git -C $repo -c user.name=t -c user.email=t@t commit -qm slow
S=http://127.0.0.1:$PISCO_PORT
mkdir -p $T/launcher/assets && echo '<!doctype html><title>launcher</title>' > $T/launcher/index.html && echo 'export {}' > $T/launcher/assets/a.js
# a stand-in for the store's built pages (cloud/apps/store/dist), each page saying which it is
mkdir -p $T/store-pages/apps $T/store-pages/assets $T/no-store-pages
for p in index apps apps/doom library 404; do echo "<!doctype html><title>store $p</title>" > $T/store-pages/$p.html; done
echo 'export {}' > $T/store-pages/assets/a.js
PISCO_LAUNCHER=$T/launcher PISCO_STORE_PAGES=$T/store-pages $P serve > $T/serve.log 2>&1 & srv=$!
for _ in $(seq 50); do curl -sf $S/v1/version > $T/version.json && break; sleep 0.1; done
grep -q '"api":1' $T/version.json || bad "pisco serve: GET /v1/version: $(cat $T/version.json $T/serve.log)"
tok=$(node -pe 'JSON.parse(require("fs").readFileSync(process.argv[1])).token' $PISCO_HOME/serve.json)
api() { curl -s -H "Authorization: Bearer $tok" "$@"; }
# the launcher's pages (launcher/README.md): a file, its page for an address with no file, isolated; nothing outside it
curl -s -D $T/l.h $S/launcher/ | grep -q '<title>launcher' && grep -qi '^cross-origin-embedder-policy: require-corp' $T/l.h || bad "pisco serve: /launcher/: $(cat $T/l.h)"
curl -s $S/launcher/game/doom | grep -q '<title>launcher' || bad "pisco serve: /launcher/game/doom is not the launcher's page"
curl -s -D - -o /dev/null $S/launcher/assets/a.js | grep -qi '^content-type: text/javascript' || bad "pisco serve: /launcher/assets/a.js"
[ "$(curl -s -o /dev/null -w '%{http_code}' $S/launcher/assets/none.js)" = 404 ] || bad "pisco serve: a missing file below /launcher/ is not a 404"
[ "$(curl -s --path-as-is -o /dev/null -w '%{http_code}' $S/launcher/../../serve.json)" = 404 ] || bad "pisco serve: /launcher/ left its folder"
# the store's pages (docs/spec/local.md): the site's addresses, isolated; a page not there is its 404.html
code() { curl -s --path-as-is -o $T/s.body -D $T/s.h -w '%{http_code}' "$@"; }
[ "$(code $S/)" = 200 ] && grep -q '<title>store index<' $T/s.body && grep -qi '^cross-origin-embedder-policy: require-corp' $T/s.h && grep -qi '^cross-origin-opener-policy: same-origin' $T/s.h && grep -qi '^content-type: text/html' $T/s.h && grep -qi '^cache-control: no-cache' $T/s.h || bad "pisco serve: / is not the store's index.html: $(cat $T/s.h $T/s.body)"
for a in library 'library?app=x' apps apps/doom; do
  [ "$(code "$S/$a")" = 200 ] && grep -q "<title>store ${a%%\?*}<" $T/s.body || bad "pisco serve: /$a is not the store's ${a%%\?*}.html: $(head -c 200 $T/s.body)"
done
[ "$(code $S/assets/a.js)" = 200 ] && grep -q 'export' $T/s.body && grep -qi '^cache-control: public, max-age=31536000, immutable' $T/s.h && grep -qi '^content-type: text/javascript' $T/s.h || bad "pisco serve: /assets/a.js: $(cat $T/s.h)"
[ "$(code $S/nothing)" = 404 ] && grep -q '<title>store 404<' $T/s.body || bad "pisco serve: /nothing is not the store's 404.html with a 404: $(head -c 200 $T/s.body)"
[ "$(code $S/assets/missing.js)" = 404 ] && ! grep -q '<title>store' $T/s.body || bad "pisco serve: a missing file is not a plain 404"
[ "$(code $S/../x)" = 404 ] && ! grep -q '<title>store' $T/s.body || bad "pisco serve: /../x is not a 404"
[ "$(code $S/../../serve.json)" = 404 ] && ! grep -q token $T/s.body || bad "pisco serve: the store's pages left their folder"
[ "$(code $S/apps/)" = 404 ] || bad "pisco serve: /apps/ (an empty segment) is not a 404"
code $S/v1/version > /dev/null; grep -q '"api":1' $T/s.body || bad "pisco serve: with the store's pages, /v1/version is not the API"
code $S/launcher/ > /dev/null; grep -q '<title>launcher' $T/s.body || bad "pisco serve: with the store's pages, /launcher/ is not the launcher"
[ "$(code $S/play/0.0.0/)" = 404 ] && ! grep -q '<title>store' $T/s.body || bad "pisco serve: /play/ of another version is the store's"
[ "$(curl -s -o /dev/null -w '%{http_code}' -X POST $S/v1/install -d '{"app":"hello32"}')" = 401 ] || bad "pisco serve: an install without the token was taken"
[ "$(curl -s -o /dev/null -w '%{http_code}' -H 'Host: pisco.example' $S/v1/apps)" = 421 ] || bad "pisco serve: answered another host name (DNS rebinding)"
[ "$(api -o /dev/null -w '%{http_code}' -H 'Origin: https://pisco.example' -X POST $S/v1/install -d '{"app":"hello32"}')" = 403 ] || bad "pisco serve: took an install from another origin"
curl -s -i -X OPTIONS -H 'Origin: https://pisco.rccpr.tech' -H 'Access-Control-Request-Private-Network: true' $S/v1/version | grep -qi '^access-control-allow-private-network: true' || bad "pisco serve: no Private Network Access answer to the store's origin"
# an install, its events read to the end: every line JSON, the steps by name, done
api -N -X POST $S/v1/install -d '{"app":"hello32"}' > $T/api.ndjson
node -e 'const ls = require("fs").readFileSync(process.argv[1], "utf8").trim().split("\n").map((l) => JSON.parse(l)), steps = new Set(ls.filter((e) => e.event === "step").map((e) => e.step));
for (const s of ["check", "unpack", "read", "compile", "system", "pack"]) if (!steps.has(s)) throw new Error(`no step ${s}`);
if (!ls.some((e) => e.event === "step-done" && typeof e.seconds === "number")) throw new Error("no step-done with its seconds");
if (!ls.some((e) => e.event === "done" && e.app === "hello32")) throw new Error("no done"); if (ls.at(-1).state !== "done") throw new Error(`ends ${JSON.stringify(ls.at(-1))}`)' $T/api.ndjson || bad "pisco serve: the install's events: $(tail -3 $T/api.ndjson)"
api $S/v1/apps | grep -q '"name":"hello32"' || bad "pisco serve: GET /v1/apps has no hello32"
api $S/v1/space | grep -q '"apps":[1-9]' || bad "pisco serve: GET /v1/space: $(api $S/v1/space)"
# another, stopped midway (its input comes 256 bytes a tenth of a second), then installed again
rm -rf $PISCO_HOME/inputs
id=$(api -X POST "$S/v1/install?stream=0" -d '{"app":"@someone/slow","fetch":true}' | node -pe 'JSON.parse(require("fs").readFileSync(0)).id')
api -N $S/v1/jobs/$id/events > $T/slow.ndjson & ev=$!
for _ in $(seq 100); do grep -q '"bytes":[1-9]' $T/slow.ndjson && break; sleep 0.1; done
grep -q '"bytes":[1-9]' $T/slow.ndjson || bad "pisco serve: the slow download's bytes were not said: $(tail -2 $T/slow.ndjson)"
api -X POST $S/v1/jobs/$id/cancel | grep -q '"safe"' || bad "pisco serve: cancel does not say that stopping is safe"
wait $ev
tail -1 $T/slow.ndjson | grep -q '"state":"cancelled"' || bad "pisco serve: cancelled, but the job ended: $(tail -1 $T/slow.ndjson)"
[ -e $PISCO_HOME/apps/slow ] && bad "pisco serve: a cancelled install left the app"
[ -z "$(ls -A $PISCO_HOME/inputs/sha256 $PISCO_HOME/tmp 2>/dev/null | grep -v ':$' | grep .)" ] || bad "pisco serve: a cancelled install left: $(ls -A $PISCO_HOME/inputs/sha256 $PISCO_HOME/tmp)"
api -N -X POST $S/v1/install -d '{"app":"@someone/slow","fetch":true}' > $T/slow2.ndjson
tail -1 $T/slow2.ndjson | grep -q '"state":"done"' || bad "pisco serve: installing again after a cancel: $(tail -3 $T/slow2.ndjson)"
$P run slow > $T/run-slow.txt 2>&1; grep -q PASS $T/run-slow.txt || bad "the app installed through pisco serve does not run"
api -X DELETE $S/v1/apps/slow | grep -q '"removed"' || bad "pisco serve: DELETE /v1/apps/slow"
kill $srv 2>/dev/null; wait $srv 2>/dev/null
# without the store's pages (a folder with no index.html, so that a checkout's cloud/apps/store/dist is not taken), /
# is the line of text it was, and another address a 404. The catalogue and its pictures, for the store's pages: the
# catalogue as PISCO reads it, a picture fetched once from the store's site (here the test's web server) and kept
mkdir -p $T/web/media/x/0.0.0; echo picture > $T/web/media/x/0.0.0/poster.png; rm -rf $root/out/pisco-cache/media/x
echo '{"schema":1,"apps":[{"name":"x"}]}' > $T/catalogue.json
PISCO_STORE_PAGES=$T/no-store-pages PISCO_STORE=$W PISCO_CATALOGUE=$T/catalogue.json $P serve > $T/serve2.log 2>&1 & srv=$!
for _ in $(seq 50); do curl -sf $S/v1/version > /dev/null && break; sleep 0.1; done
curl -s -D $T/s.h $S/ | grep -q "^PISCO .* on this computer" && grep -qi '^content-type: text/plain' $T/s.h || bad "pisco serve: without the store's pages, / is not the line of text: $(cat $T/s.h $T/serve2.log)"
[ "$(curl -s -o /dev/null -w '%{http_code}' $S/library)" = 404 ] || bad "pisco serve: without the store's pages, /library is not a 404"
[ "$(code $S/catalogue/index.json)" = 200 ] && grep -q '"name":"x"' $T/s.body && grep -qi '^cross-origin-embedder-policy: require-corp' $T/s.h || bad "pisco serve: /catalogue/index.json: $(cat $T/s.h $T/s.body)"
[ "$(code $S/media/x/0.0.0/poster.png)" = 200 ] && grep -q picture $T/s.body && grep -qi '^content-type: image/png' $T/s.h || bad "pisco serve: /media/ did not fetch the store's picture: $(cat $T/s.h $T/s.body)"
grep -qi '^content-security-policy: sandbox' $T/s.h || bad "pisco serve: a file of /media/ opened as a page is a page of this origin: $(cat $T/s.h)"
rm $T/web/media/x/0.0.0/poster.png
[ "$(code $S/media/x/0.0.0/poster.png)" = 200 ] && grep -q picture $T/s.body || bad "pisco serve: /media/ did not keep the picture it fetched"
[ "$(code $S/media/x/0.0.0/none.png)" = 404 ] || bad "pisco serve: a picture the site has not is not a 404"
[ "$(code $S/media/../../serve.json)" = 404 ] && ! grep -q token $T/s.body || bad "pisco serve: /media/ left its folder"
kill $srv 2>/dev/null; wait $srv 2>/dev/null
# Ctrl-C on pisco install (a TERM here: a script's background job does not take SIGINT): what it left is removed by
# the next install
rm -rf $PISCO_HOME/inputs
$P install @someone/slow --yes --json > $T/ctrlc.ndjson 2>&1 & ci=$!
for _ in $(seq 100); do grep -q '"bytes":[1-9]' $T/ctrlc.ndjson && break; sleep 0.1; done
pkill -P $ci 2> /dev/null; kill $ci 2> /dev/null; wait $ci 2> /dev/null
ls -A $PISCO_HOME/inputs/sha256 | grep -q '^\.fetch' || bad "Ctrl-C on pisco install left nothing to remove (the test did not stop it midway?): $(tail -2 $T/ctrlc.ndjson)"
$P install hello32 > /dev/null 2>&1 || bad "pisco install after a Ctrl-C"
[ -z "$(ls -A $PISCO_HOME/inputs/sha256 $PISCO_HOME/tmp 2>/dev/null | grep -v ':$' | grep .)" ] || bad "what a Ctrl-C left was not removed by the next install: $(ls -A $PISCO_HOME/inputs/sha256 $PISCO_HOME/tmp)"
kill $web 2>/dev/null
# pisco open takes PISCO's one port every time (the page keeps saves by origin, port included): with Chrome, a file
# saved in the page of the first run is found by the page of the second
chrome=$(command -v ${CHROME:-google-chrome} || true); rm -rf $T/chrome
for n in 1 2; do
  (cd $T/elsewhere && exec $P open hello32 --no-browser > $T/open$n.txt 2>&1) & o=$!
  for _ in $(seq 50); do grep -q "^hello32: http" $T/open$n.txt 2> /dev/null && break; sleep 0.1; done
  grep -q "^hello32: http://127.0.0.1:$PISCO_PORT/" $T/open$n.txt || bad "pisco open did not take PISCO's port: $(cat $T/open$n.txt)"
  url=$(sed -n 's/^hello32: \(http:[^ ]*\)$/\1/p' $T/open$n.txt)
  if [ -n "$chrome" ]; then
    m=$([ $n = 1 ] && echo write || echo read)
    CHROME=$chrome node tests/open-saves.mjs "$url" $T/chrome hello32 $m > $T/saves$n.txt 2>&1 || bad "pisco open, run $n ($m): $(cat $T/saves$n.txt)"
    # the first Chrome gone, its profile (and the saved file in it) let go, before the second opens it
    for _ in $(seq 100); do [ -L $T/chrome/SingletonLock ] || [ -e $T/chrome/SingletonLock ] || break; sleep 0.1; done
  fi
  kill $o 2> /dev/null; wait $o 2> /dev/null
done
[ -n "$chrome" ] || echo "pisco open: no Chrome here: the saved file across two runs is not checked (only the port)"

# 6. a registry
node tests/registry.mjs $T $T/rport & reg=$!
for _ in $(seq 50); do [ -s $T/rport ] && break; sleep 0.1; done; R=127.0.0.1:$(cat $T/rport)/pisco
$P install hello32 > /dev/null 2>&1 || bad "pisco install hello32 (for the registry)"
$P push hello32 $R/hello32:1 > $T/push.log 2>&1 && bad "pushed without credentials"
grep -q "no token\|credentials" $T/push.log || bad "refused without credentials, but not saying so: $(tail -1 $T/push.log)"
export PISCO_REGISTRY_TOKEN=secret
$P push hello32 $R/hello32:1 > $T/push.log 2>&1 || { tail -3 $T/push.log; bad "pisco push hello32"; }
digest=$(grep -o 'sha256:[0-9a-f]*' $T/push.log | tail -1)
$P push hello32 $R/hello32:1 > $T/push2.log 2>&1; grep -q "0 blobs sent" $T/push2.log || bad "a second push sent blobs again: $(tail -1 $T/push2.log)"   # (not piped into grep -q: with pipefail, grep leaving early fails the push)
$P remove hello32 > /dev/null
unset PISCO_REGISTRY_TOKEN
$P pull $R/hello32:1 > $T/pull.log 2>&1 || { tail -3 $T/pull.log; bad "pisco pull by tag"; }
$P run hello32 > $T/run4.txt 2>&1; grep -q PASS $T/run4.txt || bad "the pulled hello32 does not run: $(tail -3 $T/run4.txt)"
grep -q "oci:$R/hello32:1@$digest" $PISCO_HOME/apps/hello32/index.json || bad "the pulled image does not say where it came from"
$P pull $R/hello32@$digest --as hello-pinned > /dev/null 2>&1 || bad "pisco pull by digest"
[ -d $PISCO_HOME/apps/hello-pinned ] || bad "pull --as did not name the app"
out=$(PISCO_REGISTRY_TOKEN=secret $P push hello-third $R/hello-third:1 2>&1) && bad "an app made of the user's files was pushed"
echo "$out" | grep -q "local-only" || bad "a local-only app refused, but not saying why: $out"
kill $reg 2>/dev/null

# 7. permissions
printf '\n[permissions]\nnetwork = true\n' >> $T/hello-again/recipe.toml
$P install $T/hello-again > $T/perm.log 2>&1 || { tail -3 $T/perm.log; bad "installing an app that asks for a network"; }
grep -q "may be given a network" $T/perm.log || bad "pisco install did not say the app may be given a network"
$P run hello-again > $T/net.txt 2>&1; grep -q PASS $T/net.txt || bad "the app that asks for a network does not run: $(tail -2 $T/net.txt)"
$P remove hello-third > /dev/null; $P remove hello32 > /dev/null; $P remove hello-pinned > /dev/null; $P remove hello-again > /dev/null

# 8. no checkout: a kit, installed as a release's archive, builds and runs hello32 alone
V=$(sed -n 's/^version = "\(.*\)"/\1/p' crates/pisco/Cargo.toml)   # the version being released: the kit's, its tag's, its images'
K=$(mktemp -d /tmp/pisco-kit.XXXXXX)   # outside the repository: nothing of the checkout may be found from there
unset SW_ROOT
$P kit $K/kit --launcher $T/launcher --store $T/store-pages > /dev/null && [ -f $K/kit/launcher/index.html ] || bad "pisco kit (with --launcher)"
[ -f $K/kit/store/index.html ] && [ -f $K/kit/store/404.html ] && [ -f $K/kit/store/apps/doom.html ] && [ -f $K/kit/store/assets/a.js ] || bad "pisco kit --store: the store's pages are not in the kit as store/"
$P kit $K/kit-bad --store $T/no-store-pages > /dev/null 2>&1 && bad "pisco kit --store took a folder that is not the store's pages"
rel=$K/rel/download/v$V; mkdir -p $rel && tar -czf $rel/pisco-$(uname -s | sed 's/Linux/linux/;s/Darwin/macos/')-$(uname -m | sed 's/aarch64/arm64/;s/amd64/x86_64/').tar.gz -C $K/kit . && (cd $rel && sha256sum *.tar.gz > SHA256SUMS)
mkdir -p $K/bad/download/v$V && cp $rel/*.tar.gz $K/bad/download/v$V/ && sed 's/^[0-9a-f]*/0000000000000000000000000000000000000000000000000000000000000000/' $rel/SHA256SUMS > $K/bad/download/v$V/SHA256SUMS
PISCO_HOME=$K/refused PISCO_RELEASES=file://$K/bad sh packaging/install.sh $V > $K/refused.log 2>&1 && bad "install.sh installed an archive whose sha256 is not SHA256SUMS'"
grep -q "not installed" $K/refused.log || bad "install.sh refused, but not saying why: $(tail -1 $K/refused.log)"
[ -e $K/refused/kit/$V ] && bad "install.sh kept a refused archive"

# 8b. pisco upgrade, from the installed program. The latest release first has only its checksums: when
# the one for this machine matches the installed archive, the command needs nothing else.
latest=$K/rel/latest/download; mkdir -p "$latest"; cp "$rel/SHA256SUMS" "$latest/"
export PISCO_HOME="$K/upgrade home" PISCO_RELEASES=file://$K/rel
sh packaging/install.sh "$V" > "$K/upgrade.log" 2>&1 || bad "install before upgrade: $(cat "$K/upgrade.log")"
active="$PISCO_HOME/bin/pisco"
out=$("$active" upgrade 2>&1) && grep -q "up to date" <<< "$out" || bad "pisco upgrade of the current kit: $out"
out=$("$P" upgrade 2>&1) && bad "pisco upgrade from a checkout changed a separate installation"
grep -q 'install.sh' <<< "$out" || bad "pisco upgrade from a checkout did not say how to install: $out"
mkdir -p "$PISCO_HOME/apps" "$PISCO_HOME/saves"
echo kept > "$PISCO_HOME/apps/note"; echo kept > "$PISCO_HOME/saves/note"
cp "$K/bad/download/v$V/"* "$latest/"
out=$("$active" upgrade 2>&1) && bad "pisco upgrade took an archive with the wrong sha256"
grep -q 'not installed' <<< "$out" || bad "pisco upgrade did not say why it refused the archive: $out"
[ "$(readlink "$active")" = "../kit/$V/bin/pisco" ] || bad "a failed upgrade changed the active kit"
# Stand-ins for two other releases, with a program that prints the release's version.
archive=$(basename "$rel"/*.tar.gz)
mkdir -p "$K/other/bin" "$K/other/rt" "$K/other/bases"
for v in 0.0.0 "${V%.*}.$((${V##*.} + 10))"; do
  printf '{"schema":1,"pisco":"%s","lifter":"test"}\n' "$v" > "$K/other/kit.json"
  printf '#!/bin/sh\necho "pisco %s"\n' "$v" > "$K/other/bin/pisco"
  chmod +x "$K/other/bin/pisco"; cp "$K/other/bin/pisco" "$K/other/bin/lifter"
  tar -czf "$latest/$archive" -C "$K/other" . && (cd "$latest" && sha256sum "$archive" > SHA256SUMS)
  out=$("$active" upgrade 2>&1) || bad "pisco upgrade with $v: $out"
  if [ "$v" = 0.0.0 ]; then
    [ "$(readlink "$active")" = "../kit/$V/bin/pisco" ] && [ ! -e "$PISCO_HOME/kit/$v" ] || bad "pisco upgrade installed an older release"
  else
    [ "$("$active" --version)" = "pisco $v" ] && [ -x "$PISCO_HOME/kit/$V/bin/pisco" ] || bad "pisco upgrade did not switch kits or lost the old one: $out"
  fi
done
for path in apps saves; do grep -qx kept "$PISCO_HOME/$path/note" || bad "pisco upgrade lost $path"; done
unset PISCO_RELEASES
# 8c. a kit that only plays (the one for Windows has no lifter)
cp -r $K/kit $K/plays && rm $K/plays/bin/lifter; PL=$K/plays/bin/pisco
export PISCO_HOME=$K/plays-home
PISCO_HOME=$K/home-src $P install $root/recipes/hello32 > /dev/null 2>&1 || bad "pisco install hello32 (to copy from)"
# (an app's folder of another store: its own blobs and no other app's, and where the link to them is not followed, as from
# Windows into WSL, the store's beside it)
for how in link beside; do
  F=$K/from-$how; mkdir -p $F/apps $F/blobs/sha256; cp -r $K/home-src/apps/hello32 $F/apps/; cp $K/home-src/blobs/sha256/* $F/blobs/sha256/; echo other > $F/blobs/sha256/$(echo other | sha256sum | cut -d' ' -f1)
  [ $how = beside ] && rm $F/apps/hello32/blobs
  PISCO_HOME=$K/to-$how $PL install $F/apps/hello32 > $K/to.log 2>&1 && PISCO_HOME=$K/to-$how $PL run hello32 >> $K/to.log 2>&1; grep -q PASS $K/to.log || bad "an app's folder of another store ($how): $(cat $K/to.log)"
  [ "$(ls $K/to-$how/blobs/sha256 | wc -l)" = "$(($(ls $F/blobs/sha256 | wc -l) - 1))" ] || bad "an app's folder of another store ($how): not its own blobs alone"
done
echo '{"schema":1,"apps":[{"name":"mine","needs":"yours"},{"name":"ours","needs":"pull"}]}' > $K/plays.json
for what in "install mine --yes" "install @someone/slow --yes" "build $root/recipes/hello32"; do
  out=$(cd $K && PISCO_CATALOGUE=$K/plays.json $PL $what 2>&1) && bad "a kit with no lifter: pisco $what went on"
  grep -q "only plays apps" <<< "$out" || bad "a kit with no lifter: pisco $what does not say why: $out"
done
[ -e $PISCO_HOME/inputs ] && bad "a kit with no lifter fetched an input"
out=$(cd $K && PISCO_CATALOGUE=$K/plays.json PISCO_REGISTRY=127.0.0.1:1/none $PL install ours 2>&1) && bad "an image came from no registry"
grep -q "pulling the official image 127.0.0.1:1/none/ours:$V" <<< "$out" || bad "a kit with no lifter does not pull an official app: $out"
node -e 'const fs = require("fs"), [port, home] = process.argv.slice(1); fs.mkdirSync(home, { recursive: true });
fs.writeFileSync(`${home}/serve.json`, JSON.stringify({ port: +port, pid: process.pid, pisco: "0.0.1", token: "x" }));
require("http").createServer((q, r) => r.end(JSON.stringify({ pisco: "0.0.1" }))).listen(+port, "127.0.0.1")' $PISCO_PORT $PISCO_HOME & old=$!
for _ in $(seq 50); do curl -sf $S/v1/version > /dev/null && break; sleep 0.1; done
$PL launcher --no-browser > $K/launcher.log 2>&1; c=$?; [ $c = 3 ] && kill -0 $old 2>/dev/null || bad "pisco launcher beside another version: exit code $c, $(cat $K/launcher.log)"
$PL launcher --no-browser --replace > $K/launcher.log 2>&1 & srv=$!
for _ in $(seq 80); do curl -s $S/v1/version | grep -q "\"pisco\":\"$V\"" && break; sleep 0.1; done
curl -s $S/v1/version | grep -q '"builds":false' || bad "pisco launcher --replace, with no lifter: $(curl -s $S/v1/version) $(cat $K/launcher.log)"
kill -0 $old 2>/dev/null && bad "pisco launcher --replace left the other version's server"
kill $srv 2>/dev/null; wait $srv $old 2>/dev/null
export PISCO_HOME=$K/home
# 9. wasi-sdk from its publisher's archive (kept in $TOOLS/archives once fetched), served here: once with a byte changed,
#    once at a link that is dead, and then by a server that fails twice before it answers
host=$(case "$(uname -s)-$(uname -m)" in (Darwin-arm64) echo arm64-macos ;; (Darwin-*) echo x86_64-macos ;; (*-aarch64|*-arm64) echo arm64-linux ;; (*) echo x86_64-linux ;; esac)
url=$(awk -v h="$host" '$0 == "[wasi-sdk]" {on = 1; next} /^\[/ {on = 0} on && $1 == h' packaging/toolchain.lock | sed 's/.*url = "\([^"]*\)".*/\1/')
A=${TOOLS:-$HOME/tools}/archives; mkdir -p $A; wasi=${url##*/}
tools/setup-toolchain.sh wasi-archive > $K/archive.log 2>&1 || bad "wasi-sdk's archive: $(tail -1 $K/archive.log)"
mkdir -p $K/served; ln -s $A/$wasi $K/served/$wasi; echo module > $K/served/tool.wasm; echo licence > $K/served/licence.txt
node tests/files.mjs $K/served $K/fport $K/files.log & files=$!
for _ in $(seq 50); do [ -s $K/fport ] && break; sleep 0.1; done
sed "s|${url%/*}/|http://127.0.0.1:$(cat $K/fport)/fail/503,reset/|" packaging/toolchain.lock > $K/toolchain.lock
sed "s|${url%/*}/|http://127.0.0.1:$(cat $K/fport)/flip/|" packaging/toolchain.lock > $K/flipped.lock
sed "s|${url%/*}/|http://127.0.0.1:$(cat $K/fport)/none/|" packaging/toolchain.lock > $K/dead.lock
sum() { sha256sum "$1" 2> /dev/null | cut -d' ' -f1 | grep . || shasum -a 256 "$1" | cut -d' ' -f1; }
{ echo 'schema = 1'; echo '[clang-wasm]'; echo 'version = "t"'
  echo "license = { url = \"http://127.0.0.1:$(cat $K/fport)/fail/503/licence.txt\", sha256 = \"$(sum $K/served/licence.txt)\" }"
  echo "wasm32-wasip1 = { url = \"http://127.0.0.1:$(cat $K/fport)/fail/reset/tool.wasm\", sha256 = \"$(sum $K/served/tool.wasm)\", size = 7, dir = \"tool-t\" }"; } > $K/module.lock
gets() { grep -c "^GET $1$" $K/files.log; }
export PISCO_TOOLCHAIN_LOCK=$K/toolchain.lock; unset WASI_SDK
out=$(PISCO_TOOLCHAIN_LOCK=$K/flipped.lock $P toolchain fetch wasi-sdk 2>&1) && bad "wasi-sdk with a byte changed was taken"
echo "$out" | grep -q "refused, and not kept" || bad "wasi-sdk with a byte changed refused, but not saying why: $out"
[ "$(gets /flip/$wasi)" = 1 ] || bad "wasi-sdk with a byte changed was asked for $(gets /flip/$wasi) times, not once"
out=$(PISCO_TOOLCHAIN_LOCK=$K/dead.lock $P toolchain fetch wasi-sdk 2>&1) && bad "wasi-sdk came from a dead link"
echo "$out" | grep -q "could not fetch .*HTTP 404" || bad "wasi-sdk at a dead link failed, but not saying why: $out"
[ "$(gets /none/$wasi)" = 1 ] || bad "a dead link was asked $(gets /none/$wasi) times, not once"
[ -z "$(ls -A $PISCO_HOME/toolchain 2> /dev/null)" ] || bad "a refused download was kept: $(ls -A $PISCO_HOME/toolchain)"
# a module and its licence, each from a server that fails once
out=$(PISCO_HOME=$K/module PISCO_TOOLCHAIN_LOCK=$K/module.lock $P toolchain fetch clang-wasm 2>&1) || bad "a server that fails once: the module was not fetched: $out"
[ "$(grep -c "trying again" <<< "$out")" = 2 ] || bad "a server that fails once: the two tries that failed are not said: $out"
cmp -s $K/served/tool.wasm $K/module/toolchain/tool-t/tool.wasm && cmp -s $K/served/licence.txt $K/module/toolchain/tool-t/licence.txt || bad "a server that fails once: the module or its licence is not the server's"
PISCO_RELEASES=file://$K/rel sh packaging/install.sh $V > $K/install.log 2>&1 || { cat $K/install.log; bad "packaging/install.sh"; }
mkdir -p $K/elsewhere/bin $K/elsewhere/recipes/hello32 && cp target/release/pisco target/release/lifter $K/elsewhere/bin/
sed -e "s|^file = \"../../|file = \"$root/|" recipes/hello32/recipe.toml > $K/elsewhere/recipes/hello32/recipe.toml
want=$($P build recipes/hello32 --out $T/hello32-checkout 2> /dev/null | tail -1)
for pisco in $PISCO_HOME/bin/pisco $K/elsewhere/bin/pisco; do
  ( cd $K/elsewhere
    v=$($pisco --version 2>&1)   # (kept, not piped into grep -q: grep leaving at the first line would fail pisco, with pipefail)
    grep -q "pisco $V" <<< "$v" || echo "FAIL: $pisco --version: $v"
    grep -q "$PISCO_HOME/kit/$V (a kit)" <<< "$v" || echo "FAIL: $pisco does not use the kit: $v"
    $pisco list | grep -q "no app is installed" || echo "FAIL: $pisco list: $($pisco list 2>&1)"
    rm -rf out; got=$($pisco build recipes/hello32 2> $K/build.log | tail -1)
    [ "$got" = "$want" ] || echo "FAIL: $pisco: hello32 from the kit is $got, from the checkout $want: $(tail -3 $K/build.log)"
    $pisco run out/images/hello32 > $K/run.txt 2>&1; grep -q PASS $K/run.txt || echo "FAIL: $pisco run hello32 from the kit: $(tail -2 $K/run.txt)" ) > $K/fails.txt 2>&1
  [ -s $K/fails.txt ] && { cat $K/fails.txt; fail=1; }
done
# a 32-bit import's stdcall size: from the kit's tables with no llvm-mingw; with neither, an error, not an empty answer
mkdir -p $K/gen $K/bare/rt/windows-x86 && cp rt/windows-x86/stdcall.txt $K/bare/rt/windows-x86/ && : > $K/gen/none.c
echo 'const char*const import_names[]={"kernel32.dll!GetStdHandle",};' > $K/gen/app.c
MINGW=/nonexistent SW_ROOT=$PISCO_HOME/kit/$V $PISCO_HOME/kit/$V/bin/pisco gen imports 32 $K/gen $K/gen/kit.c $K/gen/none.c > $K/gen/kit.log 2>&1
grep -qF '{"kernel32.dll!GetStdHandle", 4},' $K/gen/kit.c 2> /dev/null || bad "the kit's stdcall tables do not answer without llvm-mingw: $(tail -1 $K/gen/kit.log)"
out=$(MINGW=/nonexistent SW_ROOT=$K/bare $PISCO_HOME/kit/$V/bin/pisco gen imports 32 $K/gen $K/gen/bare.c $K/gen/none.c 2>&1) && bad "pisco gen imports answered without llvm-mingw and without a kit's tables: $out"
echo "$out" | grep -q "no llvm-mingw" || bad "pisco gen imports without llvm-mingw: stopped, but not saying why: $out"
[ -d $root/out/pisco-cache ] && [ -n "$(ls $PISCO_HOME/cache 2> /dev/null)" ] || bad "a build from the kit did not keep its cache in \$PISCO_HOME/cache"
[ -x $PISCO_HOME/toolchain/${wasi%.tar.gz}/bin/clang ] || bad "the kit's build did not fetch wasi-sdk into \$PISCO_HOME/toolchain"
# (two builds: a 503, a reset, and the archive, once)
n=$(gets /fail/503,reset/$wasi); [ "$n" = 3 ] || bad "wasi-sdk was asked for $n times, not three (two that fail, and once for both builds)"
kill $files 2> /dev/null; unset PISCO_TOOLCHAIN_LOCK

# 10. install pulls or builds: the official image, pushed to a test registry; the official recipes, a git repository at v<version>
kitpisco=$PISCO_HOME/kit/$V/bin/pisco
mkdir -p $K/official && cp -r recipes $K/official/ && git -C $K/official init -q && git -C $K/official add -A && git -C $K/official -c user.name=t -c user.email=t@t commit -qm recipes && git -C $K/official tag v$V
node tests/registry.mjs $K $K/rport & reg=$!
for _ in $(seq 50); do [ -s $K/rport ] && break; sleep 0.1; done
export PISCO_REGISTRY=127.0.0.1:$(cat $K/rport)/pisco PISCO_OFFICIAL_SOURCE=file://$K/official
PISCO_REGISTRY_TOKEN=secret $kitpisco push $K/elsewhere/out/images/hello32 $PISCO_REGISTRY/hello32:$V > /dev/null 2>&1 || bad "pushing hello32 to the test registry"
( export PISCO_HOME=$K/empty; cd $K/elsewhere
  $kitpisco install hello32 > $K/pull.log 2>&1 || echo "FAIL: pisco install hello32 with no checkout: $(tail -2 $K/pull.log)"
  grep -q "pulling the official image $PISCO_REGISTRY/hello32:$V" $K/pull.log || echo "FAIL: pisco install hello32 did not pull the official image: $(tail -2 $K/pull.log)"
  $kitpisco run hello32 > $K/run.txt 2>&1; grep -q PASS $K/run.txt || echo "FAIL: the pulled hello32 does not run: $(tail -2 $K/run.txt)"
  grep -q "oci:$PISCO_REGISTRY/hello32:$V@sha256:" $PISCO_HOME/apps/hello32/index.json || echo "FAIL: the pulled hello32 does not say where it came from"
  [ -z "$(ls -A $PISCO_HOME/toolchain 2> /dev/null)" ] || echo "FAIL: installing a pulled app fetched a toolchain: $(ls $PISCO_HOME/toolchain)"
  out=$($kitpisco install simple-pbr 2>&1) && echo "FAIL: an unpublished app was installed with no checkout"
  echo "$out" | grep -q "not published" || echo "FAIL: an unpublished app: not saying why: $out"
  $kitpisco search fetch > $K/search.txt 2>&1; grep -q "^fastfetch .*pisco install fastfetch" $K/search.txt || echo "FAIL: pisco search with no checkout: $(cat $K/search.txt)"
) > $K/fails.txt 2>&1; [ -s $K/fails.txt ] && { cat $K/fails.txt; fail=1; }
( export PISCO_HOME=$K/checkout-home
  $P install hello32 --pull > $K/pull2.log 2>&1 || echo "FAIL: pisco install hello32 --pull in the checkout: $(tail -2 $K/pull2.log)"
  grep -q "oci:$PISCO_REGISTRY/hello32:$V@" $PISCO_HOME/apps/hello32/index.json 2> /dev/null || echo "FAIL: --pull in the checkout did not pull"
  out=$($P install tag --pull 2>&1) && echo "FAIL: --pull of tag, made from the user's files, did something"
  echo "$out" | grep -q "it is built" || echo "FAIL: --pull of tag refused, but not saying why: $out"
) > $K/fails.txt 2>&1; [ -s $K/fails.txt ] && { cat $K/fails.txt; fail=1; }
kill $reg 2> /dev/null; unset PISCO_REGISTRY PISCO_OFFICIAL_SOURCE

# 11. listed sources: the kit's sources.toml, and the user's over it
printf '"@listed" = "file://%s"\n' $repo >> $PISCO_HOME/kit/$V/sources.toml
( export PISCO_HOME=$K/listed
  grep -q "^@listed .*(listed" <<< "$($kitpisco source list 2>&1)" || echo "FAIL: pisco source list does not show the listed source: $($kitpisco source list 2>&1)"
  $kitpisco install @listed/hello-third --input program=$exe > $K/listed.log 2>&1 || echo "FAIL: pisco install @listed/hello-third: $(tail -2 $K/listed.log)"
  grep -q "third party" $K/listed.log || echo "FAIL: a listed source's recipe was not said to be a third party's"
  grep -q "git:file://$repo#hello-third@" $PISCO_HOME/apps/hello-third/index.json 2> /dev/null || echo "FAIL: the listed app does not record its source"
  printf '[sources]\n"@listed" = "file://%s"\n' $K/official > $PISCO_HOME/sources.toml
  out=$($kitpisco install @listed/hello-third --input program=$exe 2>&1) && echo "FAIL: the user's own @listed did not win over the listed one"
  echo "$out" | grep -q "no recipes/hello-third" || echo "FAIL: the user's @listed: not the message expected: $out"
) > $K/fails.txt 2>&1; [ -s $K/fails.txt ] && { cat $K/fails.txt; fail=1; }
# 12. the catalogue, and pisco search from it with no checkout
printf '[sources]\n"@listed" = "file://%s"\n' $repo > $K/listed.toml
node tools/catalogue.mjs --out $K/cat --sources $K/listed.toml > $K/cat.log 2>&1 || { cat $K/cat.log; bad "node tools/catalogue.mjs"; }
node -e '
const fs = require("fs"), [dir, recipes] = process.argv.slice(1), j = JSON.parse(fs.readFileSync(dir + "/index.json")), html = fs.readFileSync(dir + "/index.html", "utf8");
const by = Object.fromEntries(j.apps.map((a) => [a.name, a])), bad = [];
for (const r of fs.readdirSync(recipes)) if (!by[r]) bad.push(`no ${r}`);
const want = (n, f, what) => { if (!by[n] || !f(by[n])) bad.push(`${n}: ${what}: ${JSON.stringify(by[n])}`); };
want("hello32", (a) => a.needs === "pull" && a.image === `${j.images}/hello32:${j.pisco}` && a.install === "pisco install hello32", "ready to pull");
want("tag", (a) => a.needs === "publisher" && a.inputs[0].url[0].startsWith("http") && a.inputs[0].size > 0 && a.inputs[0].sha256.length && a.inputs[0].where, "fetched from its publisher");
want("mohaa", (a) => a.needs === "yours" && a.inputs[0].sha256.length && a.inputs[0].where && a.install.includes("--input installer="), "the user'"'"'s own file");
want("narbacular-drop", (a) => a.level === "plays" && a.base === "base/windows-x86:1", "its level and base");
want("simple-pbr", (a) => a.needs === "checkout" && a.unpublished, "not published, and why");
want("@listed/hello-third", (a) => a.needs === "yours" && a.source.startsWith("git:file://"), "a listed source'"'"'s app");
if (by["@listed/scripted"]) bad.push("a listed recipe with built_by is in the catalogue");
for (const n of ["hello32", "tag", "mohaa", "@listed/hello-third"]) if (!html.includes(`id="${n}"`)) bad.push(`the page has no ${n}`);
if (bad.length) { console.log(bad.join("\n")); process.exit(1); }' $K/cat $root/recipes || bad "the catalogue is not what the recipes say"
grep -q "@listed: recipes/scripted: an input is built_by" $K/cat.log || bad "the catalogue did not say why it left @listed/scripted out: $(cat $K/cat.log)"
( export PISCO_HOME=$K/search PISCO_CATALOGUE=$K/cat/index.json; cd $K
  $kitpisco search paint > $K/search.txt 2>&1; grep -q "^tag .*pisco install tag" $K/search.txt || echo "FAIL: pisco search with no checkout, from the catalogue: $(cat $K/search.txt)"
  $kitpisco search hello-third > $K/search.txt 2>&1; grep -q "^@listed/hello-third " $K/search.txt || echo "FAIL: pisco search does not find the catalogue's listed app: $(cat $K/search.txt)"
  [ -d $PISCO_HOME/sources ] && echo "FAIL: pisco search fetched a git source although the catalogue had everything: $(ls $PISCO_HOME/sources)"
) > $K/fails.txt 2>&1; [ -s $K/fails.txt ] && { cat $K/fails.txt; fail=1; }

# 13. Steam: a Steam of the test's own (PISCO_STEAM), its second library named by libraryfolders.vdf, its app's
# folder by appmanifest_<app>.acf, a depot downloaded with the console (download_depot) in another place
S=$K/steam; dag="$S/lib2/steamapps/common/The Elder Scrolls Daggerfall/DF/dagger"
mkdir -p $S/root/steamapps "$dag/ARENA2" $S/root/ubuntu12_32/steamapps/content/app_1812390/depot_1812391/DF/DAGGER
printf '"libraryfolders"\n{\n\t"0" { "path" "%s" }\n\t"1"\n\t{\n\t\t"path"\t\t"%s"\n\t\t"apps" { "1812390" "1" }\n\t}\n}\n' $S/root $S/lib2 > $S/root/steamapps/libraryfolders.vdf
printf '"AppState"\n{\n\t"appid" "1812390"\n\t"StateFlags" "4"\n\t"installdir" "The Elder Scrolls Daggerfall"\n\t"buildid" "8808522"\n\t"InstalledDepots" { "1812391" { "manifest" "1" } }\n}\n' > $S/lib2/steamapps/appmanifest_1812390.acf
echo installed > "$dag/FALL.EXE"; echo depot > $S/root/ubuntu12_32/steamapps/content/app_1812390/depot_1812391/DF/DAGGER/FALL.EXE
export PISCO_STEAM=$S/root
out=$($P build recipes/daggerfall --files-only --out $K/df 2>&1) || bad "daggerfall from Steam's library: $out"
echo "$out" | grep -q "input: folder from Steam (installed app 1812390, Steam's build 8808522): $dag" || bad "daggerfall: not found in Steam's second library, or not said: $out"
echo "$out" | grep -q "Steam has manifest 1 of depot 1812391, the recipe was checked with" || bad "daggerfall: another manifest than the recipe's, not said: $out"
echo "$out" | grep -q "$dag (Steam has all of it installed)" || bad "daggerfall: why the installed folder was taken is not said: $out"
# an install without the recipe's depot (a game's Linux build): the downloaded depot is taken, and with none its line is given
cp $S/lib2/steamapps/appmanifest_1812390.acf $S/
sed -i.bak 's/"1812391" {/"1812399" {/' $S/lib2/steamapps/appmanifest_1812390.acf; rm $S/lib2/steamapps/appmanifest_1812390.acf.bak
out=$($P build recipes/daggerfall --files-only --out $K/df 2>&1) || bad "daggerfall, another platform's installed, the depot downloaded: $out"
echo "$out" | grep -q "the downloaded depot of app 1812390): .*depot_1812391/DF/DAGGER (the one installed in .* has depot 1812399, not 1812391" || bad "daggerfall: not the downloaded depot beside another platform's install, or not said why: $out"
mv $S/root/ubuntu12_32 $S/
out=$($P build recipes/daggerfall --files-only --out $K/df 2>&1) && bad "daggerfall built from another platform's install"
echo "$out" | grep -q "has depot 1812399, not 1812391" && echo "$out" | grep -q "console.*download_depot 1812390 1812391" && ! echo "$out" | grep -q "steam://install" || bad "only another platform's install: not said, or not how to get the right one: $out"
$P steam > $K/steam.txt 2>&1; grep -q "^daggerfall .*but not the depot the recipe wants (it has 1812399). Type .download_depot 1812390 1812391" $K/steam.txt || bad "pisco steam does not say that only another platform's is there: $(cat $K/steam.txt)"
mv $S/ubuntu12_32 $S/root/; rm $S/lib2/steamapps/appmanifest_1812390.acf
out=$($P build recipes/daggerfall --files-only --out $K/df 2>&1) || bad "daggerfall from a downloaded depot: $out"
echo "$out" | grep -q "the downloaded depot of app 1812390" || bad "daggerfall: the depot download_depot made not found: $out"
rm -rf $S/root/ubuntu12_32
out=$($P build recipes/daggerfall --files-only --out $K/df 2>&1) && bad "daggerfall built with no Steam copy and no --input"
echo "$out" | grep -q "steam://install/1812390" && echo "$out" | grep -q "download_depot 1812390 1812391" || bad "no Steam copy: not saying how to get one: $out"
mv $S/appmanifest_1812390.acf $S/lib2/steamapps/
( export PISCO_HOME=$K/steam-home PISCO_CATALOGUE=$K/cat/index.json; cd $K
  $kitpisco steam --json > $K/steam.json 2> $K/steam.err || echo "FAIL: pisco steam with no checkout: $(cat $K/steam.err)"
  node -e 'const j = JSON.parse(require("fs").readFileSync(process.argv[1])), a = j.apps.find((x) => x.app === "daggerfall");
    if (j.libraries.length !== 2 || !a || a.found?.how !== "installed" || a.found.same_manifest !== false || a.other !== null) { console.log("FAIL: pisco steam from the catalogue: " + JSON.stringify(j)); }' $K/steam.json
) > $K/fails.txt 2>&1; [ -s $K/fails.txt ] && { cat $K/fails.txt; fail=1; }
# a second Steam input, placed by a copy step (a game whose program is a depot of its own): what is said of it is what is
# said of the first
two=$K/two; mkdir -p $two/game $S/lib2/steamapps/common/Two/bin; echo exe > $two/game/two.exe; echo dll > $S/lib2/steamapps/common/Two/bin/two.dll
printf '%s\n' 'schema = 1' 'name = "two-depots"' 'from = "base/windows-x86:1"' '[[input]]' 'id = "data"' 'kind = "folder"' 'file = "game"' 'files = ["two.exe"]' \
  'unpinned = "made by this test"' '[[input]]' 'id = "engine"' 'kind = "folder"' 'file = "bin"' 'files = ["two.dll"]' 'unpinned = "made by this test"' \
  'where = "the folder with two.dll"' 'steam = { app = 7, depot = 71, manifest = "9", path = "bin" }' '[[extract]]' 'kind = "folder"' 'input = "data"' "app = 'C:\\Two'" \
  '[[extract]]' 'kind = "copy"' 'input = "engine"' "to = 'C:\\Two\\bin'" '[run]' "exe = 'C:\\Two\\two.exe'" > $two/recipe.toml
acf() { printf '"AppState" { "appid" "7" "StateFlags" "%s" "installdir" "Two" "buildid" "5" "InstalledDepots" { "%s" { "manifest" "8" } } }\n' $1 $2 > $S/lib2/steamapps/appmanifest_7.acf; }
two() { $P build $two --files-only --out $K/two-out 2>&1; }
out=$(two) && bad "a copy step's input that is nowhere: built"
for t in "--input engine=<folder>" "the environment variable ENGINE" "where: the folder with two.dll" "none of Steam's libraries on this computer has it" "steam://install/7 " "download_depot 7 71 9"; do
  echo "$out" | grep -qF -e "$t" || bad "a copy step's input that is nowhere: not said: $t: $out"
done
acf 4 72; out=$(two) && bad "a copy step's input from another platform's install: built"
echo "$out" | grep -q "has depot 72, not 71" && echo "$out" | grep -q "console.*download_depot 7 71 9" && ! echo "$out" | grep -q "steam://install" || bad "a copy step's input, another platform's install: not said, or not how to get the right one: $out"
acf 4 71; out=$(two) || bad "a copy step's input from Steam's library: $out"
echo "$out" | grep -q "input: engine from Steam (installed app 7, Steam's build 5): .*/Two/bin (Steam has all of it installed)" && echo "$out" | grep -q "engine: Steam has manifest 8 of depot 71, the recipe was checked with 9" || bad "a copy step's input from Steam's library: where from, or its other manifest, is not said: $out"
acf 1026 71; out=$(two) || bad "a copy step's input from an install that is not finished: $out"
echo "$out" | grep -q "warning: Steam has not finished installing or updating app 7" || bad "a copy step's input from an install that is not finished: not said: $out"
unset PISCO_STEAM
[ $fail = 0 ] && rm -rf $K

[ $fail = 0 ] && echo "the store: installed by name, run from another folder, a base's layer shared by two apps, removed without what the other uses; a third party's recipe by URL, @ns and owner/repo, and what it may not do refused; inputs kept, and fetched from a url; installed, followed, cancelled and installed again through pisco serve, and pisco open on one port; pushed to a registry and pulled back, and the user's files never; a network only to an app that asks; a kit, installed as a release, builds and runs hello32 with no checkout, fetching wasi-sdk by its sha256 and refusing it with a byte changed; the official image pulled with no checkout and no toolchain; a listed source by @ns, the user's own over it; the catalogue, and pisco search from it; an input in Steam's libraries, and in a depot downloaded with its console"
exit $fail
