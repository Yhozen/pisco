#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/android/nterp-off.sh LIBART OUT: a copy of the image's libart.so in which ART never chooses nterp, its
# interpreter in assembly, for a method without compiled code: the three functions that decide it
# (interpreter::IsNterpSupported, interpreter::CanRuntimeUseNterp, CanMethodUseNterp) return 0 (xor eax,eax; ret).
# On the machine nterp is lifted code like any other and runs slower than the C++ interpreter, and it is what ART
# picks on an x86-64 CPU as soon as a boot image is there. Needs nm and readelf (binutils).
set -eu
in=$1; out=$2
cp "$in" "$out"
for s in _ZN3art11interpreter16IsNterpSupportedEv _ZN3art11interpreter18CanRuntimeUseNterpEv \
  _ZN3art17CanMethodUseNterpEPNS_9ArtMethodENS_14InstructionSetE; do
  va=$(nm -D "$in" | awk -v s="$s" '$3 == s { print $1 }')
  [ -n "$va" ] || { echo "nterp-off.sh: $in has no $s" >&2; exit 1; }
  # the file offset: the loadable segment that holds the address
  off=$(readelf -lW "$in" | awk -v va=$((0x$va)) '$1 == "LOAD" { o = strtonum($2); v = strtonum($3); n = strtonum($5);
    if (va >= v && va < v + n) { print va - v + o; exit } }')
  [ -n "$off" ] || { echo "nterp-off.sh: no segment holds $s" >&2; exit 1; }
  printf '\061\300\303' | dd of="$out" bs=1 seek="$off" conv=notrunc status=none
  echo "$s: 0x$va (file offset 0x$(printf %x "$off")) returns 0"
done
