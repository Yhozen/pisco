#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/publish.sh: the official images (docs/spec/distribution.md#registries), as .github/workflows/publish.yml runs
# it, one app at a time:
#   tools/publish.sh --list           the apps it publishes: every official recipe whose inputs are all built_by, but
#                                     those packaging/registry.toml's [unpublished] leaves out (it says why)
#   tools/publish.sh --setup <app>    the tools/setup-toolchain.sh steps that making its inputs needs
#   tools/publish.sh <app>...         each app's inputs made (by the script its recipe names), its image built by
#                                     pisco build and given the annotations of its parts' licences and sources
#                                     (parts.toml, tools/parts.mjs: an app whose parts are not all said there is
#                                     refused before anything is built), run once (what it prints must be what the
#                                     app is known to print: check; an image that does not run is not pushed),
#                                     measured for the catalogue, with its poster and recording (measure: out/site/), pushed to
#                                     <registry>/<app>:<pisco's version> and :latest, then pulled back into an empty
#                                     store, which checks every blob
# Environment: PISCO_REGISTRY (default: packaging/registry.toml's images), the credentials pisco push takes
# (PISCO_REGISTRY_TOKEN, or GITHUB_TOKEN for ghcr.io), TOOLS (default ~/tools). Locally, against the test registry:
#   node tests/registry.mjs out out/rport & PISCO_REGISTRY=127.0.0.1:$(cat out/rport)/pisco PISCO_REGISTRY_TOKEN=secret tools/publish.sh hello32
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
T=${TOOLS:-$HOME/tools}; P=$root/target/release/pisco
unpublished() { awk '$0 == "[unpublished]" {on = 1; next} /^\[/ {on = 0} on && /^[a-z0-9-]+ = / {print $1}' packaging/registry.toml; }
built_by_only() { "$P" recipe "recipes/$1" --json | node -e 'const r = JSON.parse(require("fs").readFileSync(0)); process.exit(r.inputs.length && r.inputs.every((i) => i.pin.built_by) ? 0 : 1)'; }
list() {
  for u in $(unpublished); do [ -f "recipes/$u/recipe.toml" ] || { echo "packaging/registry.toml: [unpublished] $u is not an official recipe" >&2; exit 1; }; done
  local skip; skip=$(unpublished)
  for d in recipes/*/; do a=$(basename "$d"); built_by_only "$a" || continue; grep -qx "$a" <<< "$skip" || echo "$a"; done
}
# what each app's inputs are made by (its recipe's built_by), and the toolchain steps that needs
setup() { case $1 in
  hello32) echo rust mingw ;;   # (mingw: a 32-bit app's stdcall sizes come from its import libraries, tools/stdcall-sizes.sh)
  hello64) echo rust ;;
  linux-hello) echo musl ;;
  fastfetch) echo musl linux-headers mingw ;;
  neofetch|cowsay) echo musl linux-headers ;;
  doom) echo mingw dxc-linux dxil naga ;;   # its shaders: dxc, then dxil2spv and naga (fixtures/doom/build.sh)
  linux) echo musl linux-headers mingw kernel ;;   # its root has fastfetch, cowsay and bash beside busybox (tools/build-linux.sh)
  *) echo "tools/publish.sh: $1: no way to make its inputs here (say how in tools/publish.sh, or leave it out in packaging/registry.toml's [unpublished])" >&2; return 1 ;;
esac; }
make_inputs() { case $1 in
  hello32) (cd fixtures/hello && cargo build -q --release --target i686-pc-windows-msvc) ;;
  hello64) (cd fixtures/hello && cargo build -q --release --target x86_64-pc-windows-msvc) ;;
  linux-hello) fixtures/linux-hello/build.sh > /dev/null ;;
  fastfetch) tools/build-fastfetch.sh ;;
  neofetch) tools/build-neofetch.sh ;;
  cowsay) tools/build-cowsay.sh ;;
  doom) DXC=${DXC:-$T/dxc-linux/bin/dxc} fixtures/doom/build.sh ;;
  linux) tools/build-linux.sh ;;
  *) setup "$1" ;;
esac; }

# The built image run once, as a user would run it, before it is pushed: what it prints must be what the app is known
# to print. An image that does not run is not pushed (hello32's first image was pushed and pulled intact, and stopped
# at its first call: built without its stdcall sizes). What is pulled back afterwards has the same digest, so the
# same bytes.
check() { local app=$1 image=$2 log=out/publish/$1.run.log
  run() { timeout "${RUN_TIMEOUT:-600}" "$P" run "$image" "$@" < /dev/null > "$log" 2>&1; }
  case $app in
    hello32|hello64) run || return 1; grep -q '^\[PASS\]' "$log" && ! grep -q '^\[FAIL\]' "$log" ;;
    linux-hello) run || return 1; grep -q '^hello: 0 arguments' "$log" ;;
    fastfetch) SW_STRICT=1 SW_CLOCK=16667 run -- --pipe -l none || return 1; cmp -s "$log" recipes/fastfetch/traces/pipe.txt ;;
    neofetch) SW_STRICT=1 SW_CLOCK=16667 run || return 1; cmp -s "$log" recipes/neofetch/traces/pipe.txt ;;
    cowsay) SW_STRICT=1 run -- "Hello from PISCO" || return 1; grep -q '< Hello from PISCO >' "$log" && grep -q '(oo)' "$log" ;;
    # its timedemo on the null GPU back end, every frame hashed: demo1's frames, then how long it took
    doom) SW_PACE=off node tools/measure.mjs run "out/publish/$app.times.json" "$log" --first '^frame ' --how "its timedemo on the null GPU (SW_PACE=off, -hashframes -timedemo demo1): the first frame drawn" \
            -- timeout "${RUN_TIMEOUT:-600}" "$P" run "$image" -- -hashframes -timedemo demo1 < /dev/null; grep -q '^timed [0-9]* gametics' "$log" && [ "$(grep -c '^frame ' "$log")" -ge 5000 ] ;;   # (Doom ends a timedemo through its error exit)
    linux) run; tr -d '\r' < "$log" | grep -q '^Run /init as init process' ;;
    *) echo "tools/publish.sh: $app: no check of what it prints (say one in tools/publish.sh)" >&2; return 1 ;;
  esac; }

# What the release measures of an image, and its media (docs/spec/catalogue.md#what-a-release-measures), into
# out/site/ as the site lays it out: measured/<app>/<version>.json, media/<app>/<version>/. A program: run as a person
# runs it (a 100x30 terminal, its own arguments), its first line and its end timed; its output is its poster
# (poster.txt) and its recording (recording.cast, an asciicast). Doom: its first frame timed in the check above; its
# poster a frame of our own run and its recording 20 s of it with its sound, in headless Chrome (WebGPU on
# SwiftShader: tools/run-chrome.mjs; Chrome and ffmpeg needed, said and left out without them). Nothing of it goes
# into the repository.
measure() { local app=$1 image=$2 o=out/publish/$1 poster="" recording=""
  case $app in
    doom)
      if command -v "${CHROME:-google-chrome}" > /dev/null && command -v ffmpeg > /dev/null; then
        rm -f "$o.capture.mp4"
        CAPTURE=$o.capture.mp4 DURATION=20 TIMEOUT=300 node tools/run-chrome.mjs "$image" > "$o.chrome.log" 2>&1 || true
        if [ -s "$o.capture.mp4" ]; then
          ffmpeg -y -loglevel error -ss 12 -i "$o.capture.mp4" -frames:v 1 "$o.poster.png" && poster=$o.poster.png
          ffmpeg -y -loglevel error -i "$o.capture.mp4" -vf scale=640:-2 -c:v libx264 -crf 28 -preset slow -c:a aac -b:a 64k "$o.recording.mp4" && recording=$o.recording.mp4
        else echo "tools/publish.sh: $app: no recording from headless Chrome ($o.chrome.log): no poster or recording" >&2; fi
      else echo "tools/publish.sh: $app: no Chrome or no ffmpeg here: no poster or recording" >&2; fi ;;
    *)
      SW_TTY=100x30 node tools/measure.mjs run "$o.times.json" "$o.poster.txt" --cast "$o.recording.cast" --how "pisco run in a 100x30 terminal, its own arguments: its first line, and its end" \
        -- timeout "${RUN_TIMEOUT:-600}" "$P" run "$image" < /dev/null || { echo "tools/publish.sh: $app: its run for the catalogue failed ($o.poster.txt)" >&2; return 1; }
      poster=$o.poster.txt recording=$o.recording.cast ;;
  esac
  node tools/measure.mjs record "$app" "$version" "$image" "$o.times.json" out/site ${poster:+--poster "$poster"} ${recording:+--recording "$recording"} > /dev/null
  echo "== $app: measured (out/site/measured/$app/$version.json)$([ -n "$poster" ] && echo ", its poster and recording in out/site/media/$app/$version/")"
}

case ${1:-} in
  --list) cargo build -q --release -p pisco; list; exit 0 ;;
  --setup) setup "$2"; exit 0 ;;
  ''|-*) sed -n '3,18p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
cargo build -q --release -p pisco -p pisco-lifter
version=$("$P" --version | sed -n 's/^pisco //p')
registry=${PISCO_REGISTRY:-$(sed -n 's/^images = "\(.*\)"$/\1/p' packaging/registry.toml)}
mkdir -p out/publish; apps=$(list)
for app in "$@"; do
  grep -qx "$app" <<< "$apps" || { echo "tools/publish.sh: $app is not one of the apps published (tools/publish.sh --list)" >&2; exit 1; }
  # what it gives out, and under which licences: each part's licence and exact source (docs/spec/catalogue.md#parts)
  node tools/parts.mjs check "$app" || { echo "tools/publish.sh: $app: its parts, their licences and sources are not all in parts.toml: not published" >&2; exit 1; }
  t0=$(date +%s)
  echo "== $app: its inputs"; make_inputs "$app"
  echo "== $app: pisco build"; rm -rf "out/publish/$app"
  "$P" build "recipes/$app" --out "out/publish/$app" 2> "out/publish/$app.build.log" > /dev/null || { tail -20 "out/publish/$app.build.log"; exit 1; }
  PISCO_VERSION=$version node tools/parts.mjs annotate "out/publish/$app" "$app" > /dev/null
  echo "== $app: run"
  check "$app" "out/publish/$app" || { echo "tools/publish.sh: $app: its image does not run as it should, and is not pushed (out/publish/$app.run.log):" >&2; tail -5 "out/publish/$app.run.log" >&2; exit 1; }
  measure "$app" "out/publish/$app"
  for tag in "$version" latest; do
    "$P" push "out/publish/$app" "$registry/$app:$tag" | tee "out/publish/$app.push.log"
  done
  digest=$(grep -o 'sha256:[0-9a-f]*' "out/publish/$app.push.log" | tail -1)
  # what a user gets: pulled into an empty store (every blob checked against its digest)
  home=$(mktemp -d)
  PISCO_HOME=$home "$P" pull "$registry/$app:$version" > /dev/null
  grep -q "@$digest" "$home/apps/$app/index.json" || { echo "tools/publish.sh: $app: pulled, but not the manifest pushed ($digest)" >&2; exit 1; }
  echo "== $app: run, then $registry/$app:$version and :latest, $digest, pulled back ($(( $(date +%s) - t0 )) s)"
  rm -rf "$home"
done
