#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# Everything the runtime adds to or changes in the image's root tree (the x86_64-33_r02 system image unpacked, every
# APEX extracted under /apex/<name>/, /linkerconfig generated). Run as root after android/build.sh:
#   root-overlay.sh ROOT [APK...]
# Adds:
#   /data/pisco/bin/pisco-android, /data/pisco/lib/libpisco_host.so, /data/pisco/pisco.jar
#   /data/pisco/host/            the native host backend's directory (frames, input), owned by the app's uid
#   /dev/__properties__          rewritten: the image's build.prop files plus android/props.txt
#   /data/app/<pkg>/base.apk     each APK given, with its x86_64 libraries extracted to lib/x86_64/, and its data
#                                directory /data/user/0/<pkg> (/data/data a link to /data/user/0), owned by the uid
#   /data/system/, /data/misc/   empty directories some framework code writes to
#   /system/etc/public.libraries.txt   every entry marked nopreload (the original kept as .orig): the libraries stay open to apps, but the native
#                                loader no longer dlopens them all at start (13 fewer libraries mapped)
# Changes nothing else in /system, /vendor or /apex.
set -eu
HERE=$(cd "$(dirname "$0")" && pwd)
REPO=$(cd "$HERE/.." && pwd)
OUT=$REPO/out/android
R=$(realpath "$1")
shift
UID_APP=${PISCO_UID:-10100}
[ -d "$R/system/framework" ] || { echo "not an image root: $R" >&2; exit 1; }

install -d -m 755 "$R/data/pisco/bin" "$R/data/pisco/lib"
install -m 755 "$OUT/bin/pisco-android" "$R/data/pisco/bin/"
install -m 644 "$OUT/lib/libpisco_host.so" "$R/data/pisco/lib/"
install -m 644 "$OUT/pisco.jar" "$R/data/pisco/"
install -d -m 755 -o "$UID_APP" -g "$UID_APP" "$R/data/pisco/host" "$R/data/pisco/host/frames"
: > "$R/data/pisco/host/input"
chown "$UID_APP:$UID_APP" "$R/data/pisco/host/input"
install -d -m 771 "$R/data/system" "$R/data/misc" "$R/data/user/0" "$R/data/user_de/0" "$R/data/app" "$R/data/local/tmp"
[ -e "$R/data/data" ] || ln -s user/0 "$R/data/data"

# Kept from the image once, so the change is made from the original every time.
P=$R/system/etc/public.libraries.txt
[ -f "$P.orig" ] || cp "$P" "$P.orig"
awk '/^#/ || /^$/ || /nopreload/ {print; next} {print $1 " nopreload"}' "$P.orig" > "$P"

python3 "$HERE/mkprops.py" "$R/dev/__properties__" "$R/system/build.prop" "$R/vendor/build.prop" \
  "$R/product/etc/build.prop" "$R/system_ext/etc/build.prop" "$HERE/props.txt"
chmod 444 "$R/dev/__properties__"

for apk in "$@"; do
  pkg=$("$OUT/dl-aapt2/aapt2" dump packagename "$apk")
  d=$R/data/app/$pkg
  rm -rf "$d" && install -d -m 755 "$d/lib/x86_64"
  install -m 644 "$apk" "$d/base.apk"
  t=$(mktemp -d)
  if unzip -q "$apk" 'lib/x86_64/*' -d "$t" 2>/dev/null; then install -m 755 "$t"/lib/x86_64/* "$d/lib/x86_64/"; fi
  rm -rf "$t"
  install -d -m 751 -o "$UID_APP" -g "$UID_APP" "$R/data/user/0/$pkg" "$R/data/user_de/0/$pkg"
  echo "installed $pkg"
done
