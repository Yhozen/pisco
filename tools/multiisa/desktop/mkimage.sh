#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# The desktop's disk image, one erofs: Alpine's aarch64 root, and whole x86_64 and riscv64 roots under /isa. It boots as
# a distro image of unkernel's (docs/1.sdk/6.disks.md there): the base initramfs lays a writable overlay over it.
#   WORK=dir GUEST=dir WLANDR=file OUT=file.erofs [DOOM=dir] tools/multiisa/desktop/mkimage.sh
# WORK: downloads and the trees. GUEST: ../guest/build.sh's output. WLANDR: wlandr-linux-arm64 (wland-patches).
# DOOM: doom.sh's output. Needs x86-64 Linux with user namespaces: the caches GTK wants are made by the image's own
# x86_64 programs in an unprivileged chroot, and are the same bytes for the three ISAs.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd)
: "${WORK:?}" "${GUEST:?}" "${WLANDR:?}" "${OUT:?}"
ZIG=${ZIG:-zig}
isas="x86_64 aarch64 riscv64"
r=$WORK/roots img=$WORK/image
python3 "$here/apks.py" unpack "$WORK/apks" "$r"

# ---- what no program here reads
jobs=()
for a in $isas; do (
	cd "$r/$a"
	rm -rf usr/share/{man,doc,gtk-doc,help,locale,gir-1.0,installed-tests,bash-completion,zsh,fish,vala,xml,iso-codes} \
		usr/lib/girepository-1.0 usr/libexec/installed-tests usr/lib/gtk-3.0/3.0.0/printbackends lib/apk etc/apk var/cache etc/fonts
	# etc/terminfo has the terminals everybody means; of the others only foot's
	find usr/share/terminfo -type f ! -name 'foot*' -delete; find usr/share/terminfo -type d -empty -delete
	# The editor reads every language's file when it starts: 170 of them were 10 s of 18.
	find usr/share/gtksourceview-4/language-specs -name '*.lang' | grep -vE '/(def|c|cpp|cpp11|css|diff|html|ini|javascript|json|makefile|markdown|python3?|rust|sh|xml)\.lang$' | xargs rm
	find . -name '*.a' -delete
) & jobs+=($!); done
for j in "${jobs[@]}"; do wait "$j"; done # (a bare wait forgets a failure)

# ---- fonts and icons, made here for a quick start of the programs (assets.py)
share=$r/x86_64/usr/share
mkdir "$r/fonts"
python3 "$here/assets.py" font "$share/fonts/inter/Inter.ttc" "$r/fonts/Inter-Regular.ttf" "Inter Regular"
python3 "$here/assets.py" font "$share/fonts/inter/Inter.ttc" "$r/fonts/Inter-Bold.ttf" "Inter Bold"
cp "$share"/fonts/jetbrains-mono/JetBrainsMono-{Regular,Bold}.ttf "$r/fonts/"
cp "$share/fonts/inter/InterVariable.ttf" "$WORK/" # the page's own font
rm -rf "$share/fonts"; mv "$r/fonts" "$share/fonts"
icons=$WORK/icons-$(cat "$here/assets.py" "$here/apks.lock" | sha256sum | cut -c1-12)
if [ ! -d "$icons" ]; then
	rm -rf "$WORK"/icons-*; mkdir "$r/tools/icons"
	python3 "$here/assets.py" icons "$share/icons/Adwaita" "$r/tools/icons"
	(cd "$r/tools/icons" && find . -name '*.svg' | sed 's,^\./,,; s/\.svg$//') > "$r/tools/list"
	unshare -rR "$r/tools" /bin/busybox sh -c 'cd /icons && busybox xargs -P 4 -n 40 busybox sh -c "for f; do rsvg-convert -w \${f%%/*} -h \${f%%/*} \$f.svg -o \$f.png; done" x < /list'
	find "$r/tools/icons" -name '*.svg' -delete
	mv "$r/tools/icons" "$icons"
fi
# (gpicview asks for one cursor by a name of its own, and falls without it; the others are the page's)
mkdir "$r/cursors"; cp -L "$share"/icons/Adwaita/cursors/{default,fleur} "$r/cursors/"
rm -rf "$share/icons/Adwaita" "$share/icons/AdwaitaLegacy"; cp -r "$icons" "$share/icons/Desk"; mv "$r/cursors" "$share/icons/Desk/cursors"
mkdir -p "$share/themes/Desk/gtk-3.0"; cp "$here/guest/theme/gtk.css" "$share/themes/Desk/gtk-3.0/"
for a in $isas; do mkdir -p "$r/$a/etc/fonts"; cp "$here/guest/etc/fonts.conf" "$r/$a/etc/fonts/"; done

# ---- the caches (loaders, input methods, schemas, MIME types, icons, fonts), by the image's x86_64 programs
# (fontconfig's says when the fonts' folder was last changed: the image's one time, below)
time=1766620800
unshare -rR "$r/x86_64" /bin/busybox sh -euc '
	/bin/busybox --install -s /bin
	gdk-pixbuf-query-loaders > /usr/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache
	gtk-query-immodules-3.0 > /usr/lib/gtk-3.0/3.0.0/immodules.cache
	glib-compile-schemas /usr/share/glib-2.0/schemas
	gio-querymodules /usr/lib/gio/modules 2>/dev/null || true
	update-mime-database /usr/share/mime 2>/dev/null
	update-desktop-database -q /usr/share/applications || true
	for t in Desk hicolor; do gtk-update-icon-cache -qtf /usr/share/icons/$t; done
	mkdir -p /usr/share/fontconfig/cache
	touch -d @'$time' /usr/share/fonts/*.ttf /usr/share/fonts
	fc-cache /usr/share/fonts
	touch -d @'$time' /usr/share/fonts'
for a in aarch64 riscv64; do
	cp "$r/x86_64/usr/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache" "$r/$a/usr/lib/gdk-pixbuf-2.0/2.10.0/"
	cp "$r/x86_64/usr/lib/gtk-3.0/3.0.0/immodules.cache" "$r/$a/usr/lib/gtk-3.0/3.0.0/"
	# busybox's links, as its install made them
	(cd "$r/x86_64/bin" && find . -type l) | while read -r l; do [ -e "$r/$a/bin/$l" ] || cp -P "$r/x86_64/bin/$l" "$r/$a/bin/$l"; done
done

# ---- one tree: aarch64's root is the image's, usr/share is one set of files (hard links: one page cache)
rm -rf "$img"; mv "$r/aarch64" "$img"
rm -rf "$img/usr/share"; cp -a "$r/x86_64/usr/share" "$img/usr/share"
mkdir -p "$img/isa"
for a in x86_64 riscv64; do
	mv "$r/$a" "$img/isa/$a"
	rm -rf "$img/isa/$a/usr/share"; cp -al "$img/usr/share" "$img/isa/$a/usr/share"
done
mkdir -p "$img"/usr/local/{bin,sbin} "$img/usr/lib/kw" "$img/data" "$img/home/player" "$img/wad" "$img/opt/multiisa"
install -m 755 "$here/guest/kw-init" "$img/usr/local/sbin/kw-init"
install -m 755 "$WLANDR" "$img/usr/lib/kw/wlandr"
"$ZIG" cc -target aarch64-linux-musl -Os -static -s -o "$img/usr/local/bin/on" "$here/guest/on.c"
ln -s on "$img/usr/local/bin/conninfo"
for a in $isas; do
	d=$img; [ $a = aarch64 ] || d=$img/isa/$a
	"$ZIG" cc -target $a-linux-musl -Os -shared -nostdlib -fPIC -s -w -o "$d/usr/lib/libnox11.so" "$here/guest/nox11.c"
	# fontconfig reads these 90 files of rules whether or not fonts.conf names them; Compose's 5,000 sequences are read by
	# every program with text input: the dead keys on Latin letters stay
	rm -rf "$d/usr/share/fontconfig/conf.avail"
done
c=$img/usr/share/X11/locale/en_US.UTF-8/Compose
grep -E '^<dead_[a-z]*> *<([A-Za-z]|space|dead_[a-z]*)>' "$c" > "$WORK/Compose"; cat "$WORK/Compose" > "$c"; rm "$WORK/Compose"
echo multiisa > "$img/usr/lib/kw-distro"

# ---- the console programs of ../guest, by the names the first demo gave them
for a in x86_64 i386 aarch64 riscv64; do
	mkdir -p "$img/opt/multiisa/$a"
	for p in isa coremark; do
		[ -f "$GUEST/$a/$p" ] || continue
		cp "$GUEST/$a/$p" "$img/opt/multiisa/$a/"; ln -s "/opt/multiisa/$a/$p" "$img/usr/local/bin/$p-$a"
	done
done
[ ! -f "$GUEST/file/file" ] || { cp "$GUEST/file/file" "$img/usr/local/bin/"; mkdir -p "$img/usr/share/misc"; cp "$GUEST/file/magic.mgc" "$img/usr/share/misc/"; }
[ -z "${DOOM:-}" ] || cp -r "$DOOM/image/." "$img/"

# ---- the user, the settings
for root in "$img" "$img/isa/x86_64" "$img/isa/riscv64"; do
	mkdir -p "$root"/{proc,sys,dev,run,tmp,home,opt,wad,usr/local,etc/fonts}
	cat > "$root/etc/passwd" <<-X
	root:x:0:0:root:/root:/bin/sh
	player:x:1000:1000:Player:/home/player:/bin/sh
	nobody:x:65534:65534:nobody:/:/sbin/nologin
	X
	printf 'root:x:0:\naudio:x:18:player\nvideo:x:27:player\ninput:x:23:player\nplayer:x:1000:\nnobody:x:65534:\n' > "$root/etc/group"
	cp "$here/guest/etc/profile" "$root/etc/profile"
	rm -rf "$root/etc/profile.d"; mkdir "$root/etc/profile.d"
	mkdir -p "$root/etc/xdg/foot"; cp "$here/guest/etc/foot.ini" "$root/etc/xdg/foot/foot.ini"
	echo multiisa > "$root/etc/hostname"
done
h=$img/home/player
mkdir -p "$h/.config/gtk-3.0" "$h/Documents" "$h/Pictures"
cp "$here/guest/etc/gtk-settings.ini" "$h/.config/gtk-3.0/settings.ini"
cp "$here/guest/home/Welcome.txt" "$h/Documents/"
python3 "$here/guest/picture.py" "$h/Pictures/Ridges.png"

# ---- the image. Every file in it is root's; guest/kw-init gives the user their home when the machine starts.
id=multiisa-$(cd "$img" && { find . -printf '%p %y %m %l\n' | LC_ALL=C sort; find . -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum; } | sha256sum | cut -c1-12)
echo "$id" > "$img/usr/lib/kw-image"
chmod 4755 "$img/usr/local/bin/on"
rm -f "$OUT"
uuid=$(echo "$id" | sha256sum | sed -E 's/(.{8})(.{4}).(.{3}).(.{3})(.{12}).*/\1-\2-5\3-a\4-\5/')
# (zstd,15 was not done after four minutes)
mkfs.erofs --quiet -L kwroot -U "$uuid" -T $time --all-root "-z${EROFS_Z:-zstd,3}" -C65536 "$OUT" "$img"
echo "$OUT: $(($(stat -c %s "$OUT") / 1048576)) MiB, $id"
