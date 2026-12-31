#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/proofs/setup.sh [step...]: the provers of tools/proofs/run.sh, into ~/tools/proofs (PROOFS_TOOLS), outside
# the repository. Linux on x86-64. A step whose result exists is skipped; each archive is checked by its sha256.
#   cbmc   CBMC 6.11.0: its Ubuntu 22.04 package, unpacked (no root; it runs on glibc 2.34)      run.sh x86
#   tla    the TLA+ tools 1.7.4 (tla2tools.jar; TLC needs Java 11 or later)                      run.sh tla
#   lean   Lean 4.36.0, through elan 4.5.0                                                       run.sh lean
#   rocq   Rocq 9.3.0 with its standard library, built by opam 2.6.1 on OCaml 4.14.2: 10 minutes on 4 cores.
#          Needs gcc, make, m4, patch, unzip, bzip2 and GMP's headers (gmp-devel, libgmp-dev)    run.sh rocq
#   smt    Z3 5.5.0 (PyPI's wheel: its release zip wants glibc 2.43) and cvc5 1.4.2               run.sh smt
# These are a research page's tools (docs/research/formal-verification.md), so their archives are named here and not
# in packaging/toolchain.lock, the list pisco reads.
set -euo pipefail
T=${PROOFS_TOOLS:-$HOME/tools/proofs}
mkdir -p "$T"
[ "$(uname -s)-$(uname -m)" = Linux-x86_64 ] || { echo "setup: these archives are for Linux on x86-64" >&2; exit 1; }

# fetch <url> <sha256> <file>: tried again after a wait when it fails. A file that is there (a cache's, say) is checked
# too, and fetched again when it is another
fetch() {
  local got
  if [ -f "$3" ]; then
    got=$(sha256sum "$3" | cut -d' ' -f1); [ "$got" = "$2" ] && return 0
    echo "$3: sha256 $got, expected $2: fetched again"
  fi
  curl -fsSL --retry 5 --retry-all-errors --connect-timeout 30 -o "$3.part" "$1"; mv -f "$3.part" "$3"
  got=$(sha256sum "$3" | cut -d' ' -f1)
  [ "$got" = "$2" ] || { echo "$1: sha256 $got, expected $2: refused" >&2; rm -f "$3"; exit 1; }
}

cbmc() {
  [ -x "$T/cbmc/usr/bin/cbmc" ] && return 0
  fetch https://github.com/diffblue/cbmc/releases/download/cbmc-6.11.0/ubuntu-22.04-cbmc-6.11.0-Linux.deb \
    de9fa1cc4cf51c493e708a1c7608b192ad4956717b684d9c4501e22fd22d88a0 "$T/cbmc.deb"
  mkdir -p "$T/cbmc" && (cd "$T/cbmc" && ar x ../cbmc.deb && tar xf data.tar.*)
  "$T/cbmc/usr/bin/cbmc" --version
}

tla() {
  fetch https://github.com/tlaplus/tlaplus/releases/download/v1.7.4/tla2tools.jar \
    936a262061c914694dfd669a543be24573c45d5aa0ff20a8b96b23d01e050e88 "$T/tla2tools.jar"
}

lean() {
  [ -x "$T/elan/bin/lean" ] && return 0
  # elan's release, not elan.lean-lang.org/elan-init.sh: that script is the master branch's (it changed under its
  # sha256 on 2026-12-20, issue #400) and downloads the latest elan whatever its own sha256.
  fetch https://github.com/leanprover/elan/releases/download/v4.5.0/elan-x86_64-unknown-linux-gnu.tar.gz \
    797beeb1244d07a6887942f85b32b5c03339c5a69adbb24ffa6ca747eb6bd5e4 "$T/elan.tar.gz"
  tar xzf "$T/elan.tar.gz" -C "$T" elan-init
  ELAN_HOME=$T/elan "$T/elan-init" -y --no-modify-path --default-toolchain leanprover/lean4:v4.36.0
  ELAN_HOME=$T/elan "$T/elan/bin/lean" --version
}

rocq() {
  [ -x "$T/opam-root/rocq/bin/rocq" ] && return 0
  fetch https://github.com/ocaml/opam/releases/download/2.6.1/opam-2.6.1-x86_64-linux \
    b533d393a6967150d6ef41cb3d71e147e93ecbabeb59e921aa412c0ae79ebe3d "$T/opam"
  chmod +x "$T/opam"
  export OPAMROOT=$T/opam-root
  [ -d "$OPAMROOT" ] || "$T/opam" init --bare --disable-sandboxing --no-setup -y
  "$T/opam" switch list --short | grep -qx rocq || "$T/opam" switch create rocq ocaml-base-compiler.4.14.2 -y
  "$T/opam" install --switch=rocq -y rocq-core.9.3.0 rocq-prover
  "$T/opam-root/rocq/bin/rocq" --version
}

smt() {
  if [ ! -x "$T/py/bin/z3" ]; then python3 -m pip install --quiet --target "$T/py" z3-solver==5.5.0.0; fi
  if [ ! -x "$T/cvc5/cvc5-Linux-x86_64-static/bin/cvc5" ]; then
    fetch https://github.com/cvc5/cvc5/releases/download/cvc5-1.4.2/cvc5-Linux-x86_64-static.zip \
      7eb18f8c814c36a46c5a7d003983e9cfbc4b0a9828d6dd596239291bd4cc61d8 "$T/cvc5.zip"
    mkdir -p "$T/cvc5" && (cd "$T/cvc5" && unzip -q ../cvc5.zip)
  fi
}

[ $# -gt 0 ] || set -- cbmc tla lean rocq smt
for step in "$@"; do
  case $step in
    cbmc|tla|lean|rocq|smt) echo "== $step"; $step ;;
    *) echo "setup: no step $step (cbmc tla lean rocq smt)" >&2; exit 2 ;;
  esac
done
