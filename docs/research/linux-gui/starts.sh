#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# starts.sh: process starts, for a profile: $PROG (default /bin/true; PKG: installed first) 100 times, timed, over and over
if [ -n "$PKG" ]; then
  [ -d /opt/apkcache ] && ln -sf /opt/apkcache /etc/apk/cache
  apk add -q $PKG 2>&1 | tail -2
fi
ms() { read up _ < /proc/uptime; echo $(( ${up%.*}${up#*.}0 )); }
while :; do s=$(ms); i=0; while [ $i -lt 100 ]; do ${PROG:-/bin/true} 2>/dev/null; i=$((i+1)); done; echo "STARTS 100 $(( $(ms) - s )) ms"; done
