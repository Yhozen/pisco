#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# the GUI in the container: Xorg on the framebuffer (fbdev) with evdev input, a window manager and a few X apps
for e in /sys/class/input/event*; do echo "$e: $(cat $e/device/name)"; done
# (a package cache, when one is mounted at /opt/apkcache: a second start installs from it)
[ -d /opt/apkcache ] && ln -sf /opt/apkcache /etc/apk/cache
t0=$(date +%s)
# (the window manager: JWM, which brings cairo, glib and librsvg, or WM=twm, only the X libraries)
apk add -q xorg-server xf86-video-fbdev xf86-input-evdev ${WM:-jwm} xterm font-misc-misc font-cursor-misc xeyes xclock xsetroot font-dejavu fontconfig 2>&1 | tail -3
echo "apk took $(( $(date +%s) - t0 )) s"
# (LATIN_FONTS: only the ISO 8859 bitmap fonts, the cursor font and nil2: what lifted Xorg loaded before a signal's
# frame went below x86-64's red zone, docs/folded.md#linux-gui-first-tier-fast; a smaller font load for xterm, for comparisons)
if [ -n "$LATIN_FONTS" ]; then
  for f in /usr/share/fonts/misc/*.pcf.gz; do case "$f" in *ISO8859*|*/cursor.pcf.gz|*/nil2.pcf.gz) ;; *) rm -f "$f";; esac; done
  mkfontdir /usr/share/fonts/misc
fi
# no virtual console in this kernel: Xorg shares a stand-in for one (-sharevts) and never switches (-novtswitch)
# (-s 0 -dpms: no screen saver; X blanks the screen after ten idle minutes, which looked like a hang)
[ -e /dev/tty0 ] || ln -sf /dev/console /dev/tty0; [ -e /dev/tty7 ] || ln -sf /dev/console /dev/tty7
mkdir -p /etc/X11/xorg.conf.d /tmp/.X11-unix
cat > /etc/X11/xorg.conf <<'CONF'
Section "ServerFlags"
  Option "AutoAddDevices" "false"
  Option "AutoEnableDevices" "false"
  Option "DontVTSwitch" "true"
EndSection
Section "Module"
  Disable "glx"
  Disable "glamoregl"
EndSection
Section "Device"
  Identifier "fb"
  Driver "fbdev"
  Option "fbdev" "/dev/fb0"
EndSection
Section "InputDevice"
  Identifier "kbd"
  Driver "evdev"
  Option "Device" "/dev/input/event0"
EndSection
Section "InputDevice"
  Identifier "mouse"
  Driver "evdev"
  Option "Device" "/dev/input/event1"
EndSection
Section "InputDevice"
  Identifier "tablet"
  Driver "evdev"
  Option "Device" "/dev/input/event2"
EndSection
Section "ServerLayout"
  Identifier "l"
  Screen "s"
  InputDevice "kbd" "CoreKeyboard"
  InputDevice "mouse" "CorePointer"
  InputDevice "tablet" "SendCoreEvents"
EndSection
Section "Screen"
  Identifier "s"
  Device "fb"
EndSection
CONF
# (SHADOWFB, default off: Xorg draws into /dev/fb0 itself, with no copy from a buffer of its own: libshadow's copy
# of each repainted area was 45 % of a lifted xsetroot loop; SHADOWFB=on for the driver's default)
SHADOWFB=${SHADOWFB:-off}
[ -n "$SHADOWFB" ] && sed -i "s|  Option \"fbdev\" \"/dev/fb0\"|&\n  Option \"ShadowFB\" \"$SHADOWFB\"|" /etc/X11/xorg.conf
t0=$(date +%s)
# (XORG_ARGS: more of Xorg's options, -dumbSched for one; XORG_QEMU: Xorg on qemu-user, the x86-64 oracle)
X=Xorg; [ -n "$XORG_QEMU" ] && X="/.pisco/qemu-x86_64 /usr/libexec/Xorg"
$X :0 vt7 -sharevts -novtswitch -nolisten tcp -keeptty -s 0 -dpms ${XORG_ARGS} > /tmp/xorg.out 2>&1 &
# (if Xorg ends, the end of what it said, on the console: "XORG-EXITED", then "XORG:" lines)
xpid=$!; ( while kill -0 $xpid 2>/dev/null; do sleep 2; done; echo "XORG-EXITED"; tail -40 /tmp/xorg.out | sed "s/^/XORG: /" ) &
for i in $(seq 120); do [ -e /tmp/.X11-unix/X0 ] && break; sleep 0.5; done
echo "Xorg up in $(( $(date +%s) - t0 )) s"; tail -5 /tmp/xorg.out
export DISPLAY=:0
xsetroot -solid '#2e5a6b'
# (twm places a new window where the pointer clicks: RandomPlacement puts it somewhere at once)
[ "$WM" = twm ] && [ ! -e /root/.twmrc ] && { cat /usr/share/X11/twm/system.twmrc; echo RandomPlacement; } > /root/.twmrc
sleep 1; ${WM:-jwm} &   # (WM=twm: a window manager that needs only the X libraries)
xterm ${XTERM_FONT:+-fn $XTERM_FONT} ${XTERM_FA:+-fa $XTERM_FA} ${XTERM_FW:+-fw $XTERM_FW} -geometry 80x24+40+40 &
xeyes -geometry 200x150+700+60 &
xclock -geometry 200x200+700+260 &
sleep 2; echo GUI-UP
[ -n "$GUI_BENCH" ] && /opt/gui/bench.sh
[ -n "$GUI_APPS" ] && /opt/gui/apps.sh   # (more X programs: xcalc, xmessage, xfontsel, xboard)
# GTK=1: GTK 3's demo (about 60 libraries; GDK_GL=disable: no GL probe, which would load Mesa and libLLVM, and Xorg
# has no GLX here)
if [ -n "$GTK" ]; then
  apk add -q gtk+3.0-demo adwaita-icon-theme 2>&1 | tail -2
  echo "GTK-START $(date +%s)"; GDK_GL=disable gtk3-demo > /tmp/gtk.out 2>&1 &
fi
sleep 100000
