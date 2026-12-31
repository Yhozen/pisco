#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gen.sh: `pisco gen` (crates/pisco/src/gen.rs) writes the bytes the three scripts it replaced wrote
# (tools/gen-imports.sh, tools/stdcall-sizes.sh, tools/recipe-gen.py, taken from git at the commit before they were
# removed; GEN_SCRIPTS=<folder> gives them instead):
#   1. every recipe of recipes/: its recipe.gen.c (the generator's name in the first line aside) and its lifter
#      options; recipe.gen.c without a recipe. The lines `pisco gen recipe` has gained since (SINCE, below) are
#      taken out before the comparison: the scripts never wrote them, and crates/pisco/src/gen.rs's unit tests
#      check them
#   2. imports.gen.c and imports.txt of every lifted folder there is (out/*/ and out/*/prog-*/ of tools/build-app.sh's
#      fixtures, and the lifts of out/pisco-cache), with each base's runtime and all its libraries as
#      tools/build-app.sh links them, and with each recipe's own, at the folder's guest bits
# Needs the built pisco and llvm-mingw for a 32-bit table not yet in out/apis/i686.
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
P=$root/target/release/pisco; T=$root/out/gen-test; rm -rf $T; mkdir -p $T/root/tools $T/root/out
cargo build -q --release -p pisco || { echo "cargo build failed"; exit 1; }
# the scripts: from the commit before the one that removed them
S=${GEN_SCRIPTS:-}
if [ -z "$S" ]; then
  if [ -f tools/gen-imports.sh ]; then S=tools
  else
    # the last commit that had them: fetched when this clone does not have it (CI's checkout has no history)
    at=41c384465b2d8fe5901e3094d951a682f5717981
    git cat-file -e "$at:tools/gen-imports.sh" 2> /dev/null || git fetch -q --depth=1 origin "$at" 2> /dev/null
    git cat-file -e "$at:tools/gen-imports.sh" 2> /dev/null || { echo "the scripts are not in this clone and could not be fetched ($at; GEN_SCRIPTS=<folder> gives them)"; exit 1; }
    S=$T/scripts; mkdir -p $S
    for f in gen-imports.sh stdcall-sizes.sh recipe-gen.py; do git show "$at:tools/$f" > $S/$f; done
  fi
fi
for f in gen-imports.sh stdcall-sizes.sh recipe-gen.py; do cp "$S/$f" $T/root/tools/; chmod +x $T/root/tools/$f; done
# their root: this checkout's runtime and its tables of the import libraries
ln -s "$root/rt" $T/root/rt; mkdir -p out/apis/i686; ln -s "$root/out/apis" $T/root/out/apis
fail=0; n=0
same() { # what, file a, file b
  n=$((n + 1))
  cmp -s "$2" "$3" || { echo "differs: $1"; diff "$2" "$3" | head -5; fail=1; }
}

# 1. the recipes
# what recipe.gen.c has gained since the scripts: run.display's size (rt_display_w, rt_display_h), cpu.processors and five quirks
SINCE='^const int (rt_display_w = [0-9]+, rt_display_h|rt_processors|rt_longest_frame|rt_pool_work_first|rt_one_processor|rt_opengl|rt_ticks_at_once) = [0-9]+;$'
python3 -I $T/root/tools/recipe-gen.py | sed '1s|tools/recipe-gen.py|pisco gen recipe|' > $T/none.py.c
$P gen recipe | grep -v -E "$SINCE" > $T/none.rs.c
same "recipe.gen.c without a recipe" $T/none.py.c $T/none.rs.c
for d in recipes/*/; do
  a=$(basename $d); j=$T/$a.json
  $P recipe $d --json > $j 2> /dev/null || { echo "pisco recipe $d failed"; fail=1; continue; }
  python3 -I $T/root/tools/recipe-gen.py $j 2>&1 | sed '1s|tools/recipe-gen.py|pisco gen recipe|' > $T/$a.py.c
  $P gen recipe $j 2>&1 | grep -v -E "$SINCE" > $T/$a.rs.c
  same "recipe.gen.c of $a" $T/$a.py.c $T/$a.rs.c
  python3 -I $T/root/tools/recipe-gen.py --lifter-options $j > $T/$a.py.opt
  $P gen lifter-options $j | sed 's/ *--ordered$//' > $T/$a.rs.opt   # (cpu.ordered, since the scripts: gen.rs's unit test)
  same "lifter options of $a" $T/$a.py.opt $T/$a.rs.opt
done

# 2. the import tables: tools/build-app.sh's fixtures (the build step makes them) lifted here as it lifts them, and
# the lifted folders out/ has already
cargo build -q --release -p pisco-lifter || { echo "cargo build failed"; exit 1; }
for exe in fixtures/hello/target/x86_64-pc-windows-msvc/release/hello.exe fixtures/hello/target/i686-pc-windows-msvc/release/hello.exe \
    fixtures/cxx/eh.exe fixtures/dll/game/title.exe fixtures/dll/game32/title.exe out/x87/x87.exe out/crt32/crt32.exe out/crt64/crt64.exe; do
  [ -f $exe ] || continue
  d=$T/lift/$(echo $exe | tr / _); mkdir -p $d
  (cd $d && $root/target/release/lifter $root/$exe app.c --split 8 > lifter.log 2>&1) || { echo "the lifter failed on $exe ($d/lifter.log)"; fail=1; }
done
lifted=$(for f in $T/lift/*/app.env out/*/app.env out/*/prog-*/app.env out/pisco-cache/lift/*/app.env; do [ -f "$f" ] && dirname "$f"; done | head -${GEN_LIFTED:-40})
[ -n "$lifted" ] || { echo "no lifted folder: tests/run.sh build makes the fixtures"; exit 1; }
bits_of() { ( GUEST_BITS=64; . "$1/app.env"; echo $GUEST_BITS ); }
imports() { # what, bits, lifted dir, sources...
  local what=$1 bits=$2 dir=$3; shift 3; local k=$((n + 1))
  mkdir -p $T/i$k/sh $T/i$k/rs
  $T/root/tools/gen-imports.sh $bits $dir $T/i$k/sh/imports.gen.c "$@" 2> $T/i$k/sh.err || { echo "$what: gen-imports.sh failed: $(head -2 $T/i$k/sh.err)"; fail=1; return; }
  $P gen imports $bits $dir $T/i$k/rs/imports.gen.c "$@" 2> $T/i$k/rs.err || { echo "$what: pisco gen imports failed: $(head -2 $T/i$k/rs.err)"; fail=1; return; }
  same "imports.gen.c, $what" $T/i$k/sh/imports.gen.c $T/i$k/rs/imports.gen.c
  cmp -s $T/i$k/sh/imports.txt $T/i$k/rs/imports.txt || { echo "differs: imports.txt, $what"; fail=1; }
}
tables=0
for dir in $lifted; do
  bits=$(bits_of $dir)
  for b in bases/*/; do
    base=base/$(basename $b):1
    src=$($P sources $base --all-libraries 2> /dev/null | sed "s|^|$root/|") || continue
    imports "$base for $dir ($bits-bit)" $bits $dir $src; tables=$((tables + 1))
  done
done
# each recipe's own runtime, with the first lifted folder of each width
first32=$(for d in $lifted; do [ "$(bits_of $d)" = 32 ] && { echo $d; break; }; done)
first64=$(for d in $lifted; do [ "$(bits_of $d)" = 64 ] && { echo $d; break; }; done)
for d in recipes/*/; do
  src=$($P sources $d 2> /dev/null | sed "s|^|$root/|") || continue
  for dir in $first32 $first64; do imports "$(basename $d) for $dir" $(bits_of $dir) $dir $src; tables=$((tables + 1)); done
done
[ $fail = 0 ] || exit 1
echo "$n files the same as the scripts': $(ls -d recipes/*/ | wc -l) recipes, $tables import tables of $(echo $lifted | wc -w) lifted folders"
