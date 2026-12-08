#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/android/app-odex.sh /data/app/<pkg>/base.apk [PREFIX...]: the app's odex, compiled only for the classes
# whose names start with a PREFIX (default: the package's own, ExoPlayer's and okhttp's), into
# ROOT/data/local/tmp/odex/base.odex and .vdex; tools/android/build.sh installs them as the app's
# oat/x86_64/base.odex. Every method of those classes is named in a profile (profman), and dex2oat64 compiles with
# `speed-profile`: what is not named runs in the interpreter. Compiled with `speed`, everything, an app with 78,000
# methods made a 39 MB odex, too much to lift; its player code alone made 6 MB. The tools are the image's own, run
# in its root (android/run.sh --tool). --force-determinism: without it, two builds lay out the code differently,
# and the lift cache keeps code by its bytes. ROOT as for android/run.sh.
set -eu
cd "$(dirname "$0")/../.."
R=$(realpath "${ROOT:-$HOME/android-x86_64/root}")
apk=$1; shift
pkg=$(echo "$apk" | cut -d/ -f4)
[ $# -gt 0 ] || set -- "$pkg." com.google.android.exoplayer2. okhttp3.
tmp=$(mktemp -d); trap 'rm -rf "$tmp"; sudo rm -rf "$R/data/local/tmp/app-odex"' EXIT
t=/data/local/tmp/app-odex
sudo mkdir -p "$R$t" "$R/data/local/tmp/odex"
run() { ROOT=$R sh android/run.sh --tool "$@"; }

# every method of the app's dex files: dexlist prints "address size class method signature ..."
(cd "$tmp" && sudo unzip -o -q "$R$apk" 'classes*.dex')
for d in "$tmp"/classes*.dex; do sudo cp "$d" "$R$t/"; run /apex/com.android.art/bin/dexlist "$t/$(basename "$d")"; done > "$tmp/methods.txt"
grep -v '^#' "$tmp/methods.txt" | awk -v prefixes="$*" '
  BEGIN { n = split(prefixes, p, " ") }
  { c = $3; for (i = 1; i <= n; i++) if (index(c, p[i]) == 1) { gsub(/\./, "/", c); print "HSPL" c ";->" $4 $5; break } }' \
  | sort -u > "$tmp/profile.txt"
echo "$(wc -l < "$tmp/profile.txt") methods named, of $(grep -vc '^#' "$tmp/methods.txt")"
sudo cp "$tmp/profile.txt" "$R$t/profile.txt"
run /apex/com.android.art/bin/profman --create-profile-from=$t/profile.txt --apk="$apk" --dex-location="$apk" \
  --reference-profile-file=$t/app.prof
sudo rm -f "$R/data/local/tmp/odex/base.odex" "$R/data/local/tmp/odex/base.vdex"
run /apex/com.android.art/bin/dex2oat64 --dex-file="$apk" --dex-location="$apk" \
  --oat-file=/data/local/tmp/odex/base.odex --instruction-set=x86_64 --compiler-filter=speed-profile \
  --profile-file=$t/app.prof --class-loader-context='PCL[]' -j4 --force-determinism
sudo ls -l "$R/data/local/tmp/odex/"
