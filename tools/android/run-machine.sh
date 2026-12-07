#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/android/run-machine.sh <log> <command...>: the Android runtime's machine (out/images/android) in Node, running
# the command inside the system image's root (recipes/android/init), its console and the host's notes into <log>.
# What it meets is lifted into PISCO_LIFT_CACHE (default out/android-vm/lifted), kept with its image
# (PISCO_LIFT_KEEP). Environment: MEM (the machine's MiB, default 1024), JOBS (clang's, default 2), KARGS (more of
# the kernel's command line), and the host's SW_* (SW_NET=1, SW_SCREEN, SW_INPUT, SW_SHOT, SW_DISK: default disk.img).
cd "$(dirname "$0")/../.." || exit 1
CL="$(sed -n 's/^cmdline = "\(.*\)"$/\1/p' recipes/android/recipe.toml)"
log=$1; shift
SW_DATE=${SW_DATE:-$(date +%s)} JOBS=${JOBS:-2} PISCO_LIFT_KEEP=1 PISCO_LIFT_CACHE=${PISCO_LIFT_CACHE:-$PWD/out/android-vm/lifted} SW_MEMORY=${MEM:-1024} SW_DISK=${SW_DISK:-disk.img} \
  SW_CMDLINE="$CL ${KARGS:-} -- $*" target/release/pisco run out/images/android > "$log" 2>&1 < /dev/null
