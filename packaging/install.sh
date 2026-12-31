#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# packaging/install.sh [version]: pisco for this machine, from this repository's GitHub releases, into ~/.pisco
# (docs/images.md#installing-pisco). The archive for this OS and CPU (pisco-<os>-<cpu>.tar.gz: pisco, the lifter and
# the kit) is checked against the release's SHA256SUMS, unpacked into $PISCO_HOME/kit/<version>, and
# $PISCO_HOME/bin/pisco is made a link to its pisco. Nothing is run from the archive before it is checked.
#   curl -fsSL https://github.com/Yhozen/pisco/releases/latest/download/install.sh | sh
#   sh install.sh 0.2.0
# Environment: PISCO_HOME (default ~/.pisco), PISCO_RELEASES (where the releases are; default
# https://github.com/Yhozen/pisco/releases: <it>/latest/download/<file> and <it>/download/v<version>/<file>)
set -eu
home=${PISCO_HOME:-$HOME/.pisco}
releases=${PISCO_RELEASES:-https://github.com/Yhozen/pisco/releases}
# pisco upgrade runs the copy of this script built into it, with its own version.
current=
if [ "${1:-}" = --upgrade ]; then current=$2; shift 2; fi
case "$(uname -s)" in Linux) os=linux ;; Darwin) os=macos ;; *) echo "install.sh: $(uname -s): pisco is built for Linux and macOS" >&2; exit 1 ;; esac
case "$(uname -m)" in x86_64|amd64) cpu=x86_64 ;; arm64|aarch64) cpu=arm64 ;; *) echo "install.sh: $(uname -m): pisco is built for x86-64 and arm64" >&2; exit 1 ;; esac
if [ -n "${1:-}" ]; then from=$releases/download/v${1#v}; else from=$releases/latest/download; fi
name=pisco-$os-$cpu.tar.gz
sha() { if command -v sha256sum > /dev/null; then sha256sum "$1"; else shasum -a 256 "$1"; fi | cut -d' ' -f1; }
mkdir -p "$home"; tmp=$(mktemp -d "$home/.install.XXXXXX"); trap 'rm -rf "$tmp"' EXIT
curl -fsSL --proto '=https,http,file' -o "$tmp/SHA256SUMS" "$from/SHA256SUMS" || { echo "install.sh: no SHA256SUMS at $from" >&2; exit 1; }
want=$(awk -v n="$name" '$2 == n || $2 == "*" n {print $1}' "$tmp/SHA256SUMS")
[ -n "$want" ] || { echo "install.sh: SHA256SUMS has no line for $name" >&2; exit 1; }
if [ -n "$current" ] && [ "$want" = "$(cat "$home/kit/$current/.archive-sha256" 2>/dev/null)" ]; then
    echo "pisco $current is up to date"
    exit 0
fi
echo "pisco: fetching $from/$name"
curl -fSL --proto '=https,http,file' --progress-bar -o "$tmp/$name" "$from/$name" || { echo "install.sh: no $name at $from" >&2; exit 1; }
got=$(sha "$tmp/$name")
[ "$got" = "$want" ] || { echo "install.sh: $name has sha256 $got, SHA256SUMS says $want: not installed" >&2; exit 1; }
mkdir "$tmp/kit"; tar -xzf "$tmp/$name" -C "$tmp/kit"
# The version becomes a folder name. Even a Bun prerelease has the stable version in kit.json.
version=$(sed -En 's/.*"pisco": *"([0-9]+\.[0-9]+\.[0-9]+)".*/\1/p' "$tmp/kit/kit.json")
case "$version" in ''|*[!0-9.]*) echo "install.sh: invalid pisco version in kit.json" >&2; exit 1 ;; esac
for bin in pisco lifter; do
    [ -f "$tmp/kit/bin/$bin" ] && [ -x "$tmp/kit/bin/$bin" ] || { echo "install.sh: $name has no executable bin/$bin" >&2; exit 1; }
done
[ -d "$tmp/kit/bases" ] && [ -d "$tmp/kit/rt" ] || { echo "install.sh: $name is not a complete kit" >&2; exit 1; }
if [ -n "$current" ]; then
    # Compare the three numbers in order. A mirror can be behind the installed release.
    newer=$(awk -v old="$current" -v new="$version" 'BEGIN {
        split(old, a, /[.]/); split(new, b, /[.]/)
        for (i = 1; i <= 3; i++) if (a[i]+0 != b[i]+0) { print (b[i]+0 > a[i]+0); exit }
    }')
    if [ "$newer" != 1 ]; then
        echo "pisco $current is up to date (latest stable release: $version)"
        exit 0
    fi
    # The active link may have changed while the archive was downloading.
    [ "$home/bin/pisco" -ef "$home/kit/$current/bin/pisco" ] || { echo "install.sh: the active pisco changed during upgrade" >&2; exit 1; }
fi
echo "$got" > "$tmp/kit/.archive-sha256"
mkdir -p "$home/kit" "$home/bin"
ln -s "../kit/$version/bin/pisco" "$tmp/pisco"
rm -rf "$home/kit/$version"; mv "$tmp/kit" "$home/kit/$version"
mv -f "$tmp/pisco" "$home/bin/pisco"
if [ -n "$current" ]; then echo "pisco: upgraded from $current to $version"; exit 0; fi
echo "pisco $version: installed in $home/kit/$version"
case ":$PATH:" in *":$home/bin:"*) ;; *) echo "add it to your PATH: export PATH=\"$home/bin:\$PATH\"" ;; esac
for t in node git; do command -v $t > /dev/null || echo "note: no $t on this machine (docs/images.md#installing-pisco says what each is for)"; done
