#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# apps.sh: more X programs on the running desktop, each started twice (the first may run on qemu-user while lifted)
export DISPLAY=:0
[ -d /opt/apkcache ] && ln -sf /opt/apkcache /etc/apk/cache
apk add -q xcalc xmessage xfontsel xboard 2>&1 | tail -2
for r in 1 2; do
  xcalc -geometry +40+420 & xfontsel -geometry +300+430 & xboard -size small &
  xmessage -geometry +600+60 "x86-64, lifted: xmessage" &
  sleep ${APPS_WAIT:-60}; echo "APPS round $r up"; [ $r = 1 ] && { kill $(jobs -p) 2>/dev/null; sleep 2; }
done
echo APPS-DONE
