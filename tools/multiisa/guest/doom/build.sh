#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Copyright (C) 2026 Gabriel Perez <gabriel@garox.org>
# doomgeneric (GPL-2.0, github.com/ozkl/doomgeneric, pinned) with the kwfb
# backend, static for x86_64, aarch64 and riscv64 (zig cc, musl):
# $OUT/<isa>/doom. And Freedoom 0.13.0 (BSD-3-Clause) phase 1: $OUT/freedoom1.wad.
#   OUT=dir SRC=dir [BACKEND=file.c] sh build.sh      (BACKEND: another doomgeneric backend, ../../desktop/guest/)
set -eu
here=$(cd "$(dirname "$0")" && pwd)
OUT=${OUT:?} SRC=${SRC:?}
rev=e257a09527062bfb986b6e5e0780839b6cbd5b71
fd_sha=3f9b264f3e3ce503b4fb7f6bdcb1f419d93c7b546f4df3e874dd878db9688f59
mkdir -p "$SRC" "$OUT"
[ -d "$SRC/doomgeneric" ] || git clone -q https://github.com/ozkl/doomgeneric.git "$SRC/doomgeneric"
git -C "$SRC/doomgeneric" checkout -q "$rev"
d=$SRC/doomgeneric/doomgeneric
objs="dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop d_main d_mode d_net f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus i_endoom i_joystick i_scale i_sound i_system i_timer memio m_argv m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc m_random p_ceilng p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup p_sight p_spec p_switch p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky r_things sha1 sounds statdump st_lib st_stuff s_sound tables v_video wi_stuff w_checksum w_file w_main w_wad z_zone i_input i_video doomgeneric mus2mid"
srcs=$(for o in $objs; do printf '%s/%s.c ' "$d" "$o"; done)
for a in x86_64 aarch64 riscv64; do
	case $a in riscv64) cpu=-mcpu=generic_rv64+m+a+f+d+c ;; *) cpu= ;; esac
	mkdir -p "$OUT/$a"
	# shellcheck disable=SC2086
	zig cc -target $a-linux-musl $cpu -O2 -static -w -DNORMALUNIX -DLINUX -D_DEFAULT_SOURCE \
		-DDOOMGENERIC_RESX=320 -DDOOMGENERIC_RESY=200 -I"$d" $srcs "${BACKEND:-$here/doomgeneric_kwfb.c}" "$here/w_file_kw.c" -lm -o "$OUT/$a/doom"
	cp "$OUT/$a/doom" "$OUT/$a/doom.sym" # symbols kept for rv2c (same code)
	llvm-strip "$OUT/$a/doom" 2>/dev/null || true
done
if [ ! -f "$OUT/freedoom1.wad" ]; then
	z=$SRC/freedoom-0.13.0.zip
	[ -f "$z" ] || curl -fsSL -o "$z" https://github.com/freedoom/freedoom/releases/download/v0.13.0/freedoom-0.13.0.zip
	echo "$fd_sha  $z" | sha256sum -c - >/dev/null
	unzip -p "$z" freedoom-0.13.0/freedoom1.wad > "$OUT/freedoom1.wad"
	unzip -p "$z" freedoom-0.13.0/COPYING.txt > "$OUT/FREEDOOM-COPYING.txt"
fi
ls -l "$OUT"/*/doom "$OUT/freedoom1.wad"
