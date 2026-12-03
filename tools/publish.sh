#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/publish.sh: the official images (docs/spec/distribution.md#registries), as .github/workflows/publish.yml runs
# it, one app at a time:
#   tools/publish.sh --list           the apps it publishes: every official recipe whose inputs are all built_by, but
#                                     those packaging/registry.toml's [unpublished] leaves out (it says why)
#   tools/publish.sh --setup <app>    the tools/setup-toolchain.sh steps that making its inputs needs
#   tools/publish.sh <app>...         each app's inputs made (by the script its recipe names), its image built by
#                                     pisco build, pushed to <registry>/<app>:<pisco's version> and :latest, then
#                                     pulled back into an empty store, which checks every blob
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
  hello32|hello64) echo rust ;;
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

case ${1:-} in
  --list) cargo build -q --release -p pisco; list; exit 0 ;;
  --setup) setup "$2"; exit 0 ;;
  ''|-*) sed -n '3,14p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
cargo build -q --release -p pisco -p pisco-lifter
version=$("$P" --version | sed -n 's/^pisco //p')
registry=${PISCO_REGISTRY:-$(sed -n 's/^images = "\(.*\)"$/\1/p' packaging/registry.toml)}
mkdir -p out/publish; apps=$(list)
for app in "$@"; do
  grep -qx "$app" <<< "$apps" || { echo "tools/publish.sh: $app is not one of the apps published (tools/publish.sh --list)" >&2; exit 1; }
  t0=$(date +%s)
  echo "== $app: its inputs"; make_inputs "$app"
  echo "== $app: pisco build"; rm -rf "out/publish/$app"
  "$P" build "recipes/$app" --out "out/publish/$app" 2> "out/publish/$app.build.log" > /dev/null || { tail -20 "out/publish/$app.build.log"; exit 1; }
  for tag in "$version" latest; do
    "$P" push "out/publish/$app" "$registry/$app:$tag" | tee "out/publish/$app.push.log"
  done
  digest=$(grep -o 'sha256:[0-9a-f]*' "out/publish/$app.push.log" | tail -1)
  # what a user gets: pulled into an empty store (every blob checked against its digest), and run
  home=$(mktemp -d)
  PISCO_HOME=$home "$P" pull "$registry/$app:$version" > /dev/null
  grep -q "@$digest" "$home/apps/$app/index.json" || { echo "tools/publish.sh: $app: pulled, but not the manifest pushed ($digest)" >&2; exit 1; }
  echo "== $app: $registry/$app:$version and :latest, $digest, pulled back ($(( $(date +%s) - t0 )) s)"
  rm -rf "$home"
done
