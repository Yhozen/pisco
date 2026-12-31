#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/spec.sh: the specification (docs/spec/) and what pisco does are the same lists.
#   1. the keys of a recipe, pisco's hints, the extract kinds, CPU features, DLL choices, quirks, [input.steam]'s and [[input.beside]]'s keys: the rows between
#      the markers of docs/spec/recipe.md, and what `pisco recipe --keys` prints, the same in both directions
#   2. the config's fields and the layer roles of docs/spec/image.md: the schema's (config.schema.json) and pisco's;
#      drive.json's fields (an image over HTTP), web/image.mjs's
#   2b. the local server's routes, events and steps (docs/spec/local.md) are `pisco serve --list`'s
#   3. docs/spec/host.md is what tools/gen-host-spec.mjs makes of the sources, and every SW_* variable has a kind
#   4. every recipe in recipes/ is read (schema 1), in the folder of its name; a recipe with a misspelt key in any of its tables, an unknown
#      schema, an input pinned twice or a name not in a list is refused; so is a [shaders] pipelines record of a form
#      that nothing of the app reads (the page's where no pipeline state is sent: base/windows-x86 without d3d11, a base
#      without Direct3D 11, 12 or Vulkan; Direct3D 9's without its library)
#   5. the catalogue (docs/spec/catalogue.md): an app's fields are the schema's (catalogue.schema.json), and
#      tests/catalogue.mjs: what tools/catalogue.mjs writes is the schema's, each app's checked.tests is a step of
#      tests/run.sh, pisco search reads it, parts.toml is what the build scripts fetch
set -uo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); cd "$root"
P=target/release/pisco; fail=0; T=out/spec-test; rm -rf $T; mkdir -p $T
cargo build -q --release -p pisco || { echo "cargo build failed"; exit 1; }
# the rows of a marked table of a spec page: its first column's `names`, or every `name` of a marked paragraph
marked() { awk -v m="$2" '$0 == "<!-- " m " -->" {on=1; next} $0 == "<!-- /" m " -->" {on=0} on' "$1" |
  if [ "${3:-table}" = table ]; then grep '^| `' | sed 's/^| `\([^`]*\)`.*/\1/'; else grep -o '`[^`]*`' | tr -d '`'; fi; }
same() { # what, the spec's list, pisco's list
  local a b; a=$(echo "$2" | sort -u); b=$(echo "$3" | sort -u)
  if [ "$a" != "$b" ]; then echo "$1: the spec and pisco differ (< spec, > pisco):"; diff <(echo "$a") <(echo "$b") | grep '^[<>]'; fail=1; fi; }
keys=$($P recipe --keys)
of() { echo "$keys" | awk -v k="$1" '$1 == k {print $2}'; }
same "recipe keys" "$(marked docs/spec/recipe.md keys)" "$(of key)"
same "hints.pisco" "$(marked docs/spec/recipe.md hints.pisco)" "$(of hint)"
same "extract kinds" "$(marked docs/spec/recipe.md extract-kinds)" "$(of extract-kind)"
same "CPU features" "$(marked docs/spec/recipe.md cpu-features words)" "$(of cpu-feature)"
same "DLL choices" "$(marked docs/spec/recipe.md dll-choices)" "$(of dll-choice)"
same "quirks" "$(marked docs/spec/recipe.md quirks)" "$(of quirk)"
same "steam keys" "$(marked docs/spec/recipe.md steam)" "$(of steam-key)"
same "beside keys" "$(marked docs/spec/recipe.md beside)" "$(of beside-key)"
same "base keys" "$(marked docs/spec/base.md base-keys)" "$(of base-key)"
# PISCO on this computer (docs/spec/local.md): the API's routes, the events and the steps are pisco serve's
local=$($P serve --list)
for k in route:routes event:events step:steps; do same "local ${k#*:}" "$(marked docs/spec/local.md ${k#*:})" "$(echo "$local" | awk -v k=${k%%:*} '$1 == k {$1 = ""; print substr($0, 2)}')"; done
# the image: the config's fields (docs/spec/image.md) are the schema's, and the layer roles are the ones pisco writes
same "config fields" "$(marked docs/spec/image.md config)" "$(node -e 'console.log(Object.keys(JSON.parse(require("fs").readFileSync("docs/spec/config.schema.json")).properties).join("\n"))')"
same "layer roles" "$(marked docs/spec/image.md roles)" "$(grep -ohE '\(ROLE, "[a-z]+"\)|own\("[a-z]+"' crates/pisco/src/build.rs | sed -E 's/.*"([a-z]+)".*/\1/')"
# an image over HTTP: drive.json's fields are the ones web/image.mjs writes
same "drive.json fields" "$(marked docs/spec/image.md drive)" "$(node --input-type=module -e 'import { Drive, driveIndex } from "./web/image.mjs"; console.log(Object.keys(driveIndex(new Drive([]), () => "")).join("\n"))')"
# the catalogue (docs/spec/catalogue.md): its fields are the schema's; what tools/catalogue.mjs writes, and parts.toml
same "catalogue fields" "$(marked docs/spec/catalogue.md catalogue-app)" "$(node -e 'console.log(Object.keys(JSON.parse(require("fs").readFileSync("docs/spec/catalogue.schema.json")).$defs.app.properties).join("\n"))')"
same "listing keys" "$(marked docs/spec/catalogue.md listing-keys | tr -d '[]' | sed 's/\..*//')" "$(node --input-type=module -e 'import { LISTING_KEYS } from "./tools/listing.mjs"; console.log(LISTING_KEYS.join("\n"))')"
PISCO=$P node tests/catalogue.mjs > $T/catalogue.txt 2>&1 || { cat $T/catalogue.txt; fail=1; }
# sessions (docs/spec/sessions.md): the keys and steps are web/session.mjs's, every session of a recipe is read, and a
# session with an unknown step, a key that does not go with its step, or no schema is refused
same "session keys" "$(marked docs/spec/sessions.md session-keys)" "$(node --input-type=module -e 'import { SESSION_KEYS } from "./web/session.mjs"; console.log(SESSION_KEYS.join("\n"))')"
same "session steps" "$(marked docs/spec/sessions.md session-steps)" "$(node --input-type=module -e 'import { STEPS } from "./web/session.mjs"; console.log(Object.keys(STEPS).join("\n"))')"
sessions=$(node --input-type=module -e '
import fs from "node:fs"; import { checkSession } from "./web/session.mjs";
let n = 0, bad = 0;
for (const r of fs.readdirSync("recipes")) { const d = `recipes/${r}/sessions`; if (!fs.existsSync(d)) continue;
  for (const f of fs.readdirSync(d).filter((f) => f.endsWith(".json"))) { const s = JSON.parse(fs.readFileSync(`${d}/${f}`, "utf8")); try { checkSession(s); if (s.app !== r) throw new Error(`app ${s.app}, in recipes/${r}`); n++; } catch (e) { console.error(`${d}/${f}: ${e.message}`); bad++; } } }
const wrong = [{ app: "x", steps: [] }, { schema: 1, app: "x", steps: [{ jump: 1 }] }, { schema: 1, app: "x", steps: [{ wait: 1, down: true }] }, { schema: 1, app: "x", title: "x", steps: [] }];
for (const w of wrong) { try { checkSession(w); console.error(`accepted, and must not be: ${JSON.stringify(w)}`); bad++; } catch {} }
console.log(n); process.exit(bad ? 1 : 0);') || fail=1
# the host interface (docs/spec/host.md) is what the sources give, and every SW_* variable has its kind
node tools/gen-host-spec.mjs --check > $T/host.txt || { cat $T/host.txt; fail=1; }
# every recipe is read, and is in the folder of its name (docs/spec/distribution.md#sources)
n=0; for r in recipes/*/; do $P recipe "$r" --json > $T/r.json 2> $T/err || { echo "$r: $(cat $T/err)"; fail=1; }; n=$((n + 1))
  [ "$(node -p 'JSON.parse(require("fs").readFileSync(process.argv[1])).name' $T/r.json 2>/dev/null)" = "$(basename $r)" ] || { echo "$r: not the folder of its name"; fail=1; }; done
# accepted: an input with files beside it ([[input.beside]]) and an innosetup step's language, as --json gives them
sed 's/^where = .*/&\n[[input.beside]]\nfile = "Tag_setup-1.bin"\nsize = 5\nsha256 = "bb69d916e788c6a658e4b75e945efd6960ce4ddef1f5cc0ce6db86efccbe8113"/; s/^input = "installer"/&\nlanguage = "fr-FR"\nmap = { commonappdata = "-" }/' recipes/tag/recipe.toml > $T/recipe.toml
$P recipe $T --json > $T/r.json 2> $T/err || { echo "an input with files beside it: $(cat $T/err)"; fail=1; }
[ "$(node -p 'const r = JSON.parse(require("fs").readFileSync(process.argv[1])); JSON.stringify(r.inputs[0].beside)' $T/r.json 2>/dev/null)" = '[{"file":"Tag_setup-1.bin","sha256":"bb69d916e788c6a658e4b75e945efd6960ce4ddef1f5cc0ce6db86efccbe8113","size":5}]' ] || { echo "pisco recipe --json: not the input's beside: $(head -c 300 $T/r.json)"; fail=1; }
# refused: each line a change made to recipes/tag/recipe.toml (sed), and a word the error must have
bad=0
while IFS='|' read -r change want; do
  [ -z "$change" ] && continue
  sed "$change" recipes/tag/recipe.toml > $T/recipe.toml
  if out=$($P recipe $T --json 2>&1 > /dev/null); then echo "accepted, and must not be: sed '$change'"; fail=1
  elif ! echo "$out" | grep -q -- "$want"; then echo "sed '$change': refused, but the message does not say $want: $out"; fail=1
  else bad=$((bad + 1)); fi
done <<'EOF'
s/^schema = 1/schema = 2/|schema = 2
/^schema = 1/d|no schema
s/^display_name/display_nam/|display_nam is not a key of \[about\]
s/^id = "installer"/ids = "installer"/|ids is not a key of \[input\]
s/^where = /wher = /|wher is not a key of \[input\]
s/^app = /ap = /|ap is not a key of \[extract\]
s/^kind = "cab"/kind = "cabinet"/|kind = "cabinet"
s/^kind = "cab"/&\ninput = "installer"/|say exactly one of from
/^from = 'C:/d|say exactly one of from
s/^display = "1024x768"/&\ncwd = "gameroot"/|run.cwd: a folder of C:
s#^display = "1024x768"#&\ncwd = 'C:\\\\G/..'#|run.cwd: a folder of C:
s/^to = 'C:.WINDOWS.system32'/too = 'C:\\WINDOWS'/|too is not a key of \[extract\]
s/^display = /dispay = /|dispay is not a key of \[run\]
s/^features = \["fpu"/feature = ["fpu"/|feature is not a key of \[cpu\]
s/^input = "installer"/&\nroot = "x"/|innosetup: root is not one of its keys
s/^exe = /kernel = /|kernel is not a key of \[run\]
s/"cx8"\]/"cx9"]/|cx9 is not one of
s/= "builtin"/= "built-in"/|"built-in": one of native, builtin
s/^split = 16/splitt = 16/|\[hints.pisco\] splitt
s/^split = 16/width = "wasm64"/|width = "wasm64": for a 64-bit Windows app
s/^split = 16/width = "wasm16"/|"wasm32" or "wasm64"
s/^split = 16/opt = "-O2 -fplugin=x"/|after the level, LLVM's options
s/^split = 16/opt = "-mllvm -x"/|clang's level first
s/^\[hints.pisco\]/[hint.pisco]/|hint is not a key of a recipe
s/^sha256 = .*/&\nbuilt_by = "x"/|exactly one of sha256
s/^sha256 = .*/sha256 = "abc"/|64 hex digits
s/^name = "tag"/name = "Tag"/|lower-case
s#^url = .*#url = "ftp://example.org/x"#|an https://
s#^url = .*#url = ["https://example.org/x", 3]#|a string, or a list of strings
s#^sha256 = .*#unpinned = "any"#|url is for a file input pinned
s#^size = .*#size = "58 MB"#|its size in bytes
s/^\[registry\]/[quirks]\nheap_fil = 1\n[registry]/|heap_fil: not a quirk
s/^\[registry\]/[code]\nload = ["D:\\\\x.dll"]\n[registry]/|code.load: D:
s/^\[registry\]/[code]\nload = ["C:\\\\x\\\\..\\\\y.dll"]\n[registry]/|a file's whole path
s/^\[registry\]/[quirks]\nvsync = "on"\n[registry]/|quirks.vsync: "forced"
s/^\[registry\]/[quirks]\nopengl = "3.0"\n[registry]/|quirks.opengl: "2.1"
s/^\[registry\]/[quirks]\nopengl = "2.1"\n[registry]/; s#"base/windows-x86:1"#"base/linux-x64:1"#; /^display = /d|\[quirks\] opengl: for base/windows-x86
s/^\[registry\]/[quirks]\nlongest_frame = 0\n[registry]/|quirks.longest_frame: milliseconds, 1 to 1000
s/^\[registry\]/[quirks]\npool_work_first = 1001\n[registry]/|quirks.pool_work_first: milliseconds, 1 to 1000
s/^\[registry\]/[quirks]\npool_work_first = 100\n[registry]/; s#"base/windows-x86:1"#"base/linux-x64:1"#; /^display = /d|pool_work_first: for the Windows bases
s/^\[registry\]/[quirks]\none_processor = 1\n[registry]/|quirks.one_processor: true
s/^\[registry\]/[quirks]\none_processor = true\n[registry]/; s#"base/windows-x86:1"#"base/linux-x64:1"#; /^display = /d|one_processor: for base/windows-x86
s/^\[registry\]/[quirks]\nticks_at_once = 5\n[registry]/|ticks_at_once: for base/dos
s/^\[registry\]/[quirks]\nlongest_frame = 100\n[registry]/; s#"base/windows-x86:1"#"base/linux-x64:1"#; /^display = /d|longest_frame: for the Windows bases
s/^display = "1024x768"/display = "1024x768@0"/|a refresh of 1 to 1000 Hz
s/^display = "1024x768"/display = "1024x768 60Hz"/|<width>x<height>@<hz>
s/^where = .*/&\nsteam = { ap = 1 }/|ap is not a key of it
s/^where = .*/&\nsteam = { path = "x" }/|app, the app's id on Steam, is required
s/^where = .*/&\nsteam = { app = 1, manifest = "12" }/|manifest is a depot's
s/^where = .*/&\nsteam = { app = 1, depot = 2, manifest = 12 }/|a string of digits
s/^where = .*/&\nsteam = { app = 1, path = "..\/x" }/|below the app's folder
s/^where = .*/&\nsteam = 1812390/|a table
s/^libraries = .*/libraries = ["steam"]/|an input pinned by its sha256 must say which
/^url = /d;/^size = /d;s/^sha256 = .*/unpinned = "any"/;s/^where = .*/&\nsteam = { app = 1 }/;s/^libraries = .*/libraries = ["steam"]/|an input pinned by its sha256 must say which
s/^where = .*/&\nsteam = { app = 4294967296 }/;s/^libraries = .*/libraries = ["steam"]/|below 2^32
s/^where = .*/&\nbeside = [{ file = "Tag_setup-1.bin", size = 1 }]/|sha256, one sha256
s/^where = .*/&\nbeside = [{ file = "..\/x.bin", size = 1, sha256 = "bb69d916e788c6a658e4b75e945efd6960ce4ddef1f5cc0ce6db86efccbe8113" }]/|a name in the input's folder
s/^where = .*/&\nbeside = [{ file = "x.bin", size = 1, sha = "x" }]/|sha is not a key of it
s/^where = .*/&\nbeside = { file = "x.bin" }/|a list of tables
/^url = /d;/^size = /d;s/^sha256 = .*/unpinned = "any"\nbeside = [{ file = "x.bin", size = 1, sha256 = "bb69d916e788c6a658e4b75e945efd6960ce4ddef1f5cc0ce6db86efccbe8113" }]/|beside is for a file input pinned
s/^input = "installer"/&\nlanguage = "en US"/|language: a language as the installer names it
s/^input = "installer"/&\nlanguage = 1/|language: a language as the installer names it
EOF
# [shaders] pipelines: a record that nothing of the app would read is refused (docs/spec/recipe.md#shaders).
# record <what it is, for a message> <the record's first line> <`ok`, or words the error must have>: the recipe is
# $T/recipe.toml
records=0
record() {
  printf '%s\nv 01\n' "$2" > $T/record.txt
  if out=$($P recipe $T --json 2>&1 > /dev/null); then [ "$3" = ok ] || { echo "a record that begins '$2' ($1): accepted, and must not be"; fail=1; }
  elif [ "$3" = ok ]; then echo "a record that begins '$2' ($1): refused, and must not be: $out"; fail=1
  elif ! echo "$out" | grep -q -- "$3"; then echo "a record that begins '$2' ($1): refused, but the message does not say $3: $out"; fail=1; fi
  records=$((records + 1))
}
# On base/windows-x86, by the libraries. Each line the record's first line, a change made to recipes/tag/recipe.toml
# (libraries d3d9, dinput8, fmodex), and what is expected. Only d3d11 sends pipeline states there: opengl32 draws
# through the explicit records, as d3d9 does
while IFS='|' read -r head change want; do
  [ -z "$head" ] && continue
  sed "s/^\[registry\]/[shaders]\npipelines = \"record.txt\"\n[registry]/; $change" recipes/tag/recipe.toml > $T/recipe.toml
  record "tag's recipe, sed '$change'" "$head" "$want"
done <<'EOF'
pisco d3d9 pipelines 1 37 49 36 172||ok
pisco pipelines 1||This recipe's d3d9 library reads Direct3D 9's record
pisco d3d9 pipelines 1 garbage||the sizes of the runtime's four keys
pisco d3d9 pipelines 1 37 49 36||the sizes of the runtime's four keys
pisco d3d9 pipelines 2 37 49 36 172||is not a record of pipelines
pisco pipelines 1|s/"d3d9", /"d3d9", "d3d11", /|ok
pisco d3d9 pipelines 1 37 49 36 172|s/"d3d9", /"d3d9", "d3d11", /|ok
pisco pipelines 1|s/"d3d9", /"d3d11", /|ok
pisco d3d9 pipelines 1 37 49 36 172|s/"d3d9", /"d3d11", /|only base/windows-x86's d3d9 library reads
pisco pipelines 1|s/"d3d9", /"d3d9", "opengl32", /|This recipe's d3d9 library reads Direct3D 9's record
pisco d3d9 pipelines 1 37 49 36 172|s/"d3d9", /"d3d9", "opengl32", /|ok
pisco pipelines 1|s/"d3d9", /"opengl32", /|no library of this recipe reads a record
pisco d3d9 pipelines 1 37 49 36 172|s/"d3d9", /"opengl32", /|only base/windows-x86's d3d9 library reads
pisco pipelines 1|s/"d3d9", //|no library of this recipe reads a record
pisco d3d9 pipelines 1 37 49 36 172|s/"d3d9", //|only base/windows-x86's d3d9 library reads
EOF
# On the other bases, by the base. The page's record where the runtime sends pipeline states (simple-triangle-desktop,
# base/windows-x64; doom, base/xbox-series), and not where it sends none (daggerfall, base/dos); Direct3D 9's in none
while IFS='|' read -r app head want; do
  [ -z "$app" ] && continue
  { cat recipes/$app/recipe.toml; printf '\n[shaders]\npipelines = "record.txt"\n'; } > $T/recipe.toml
  record "$app's recipe" "$head" "$want"
done <<'EOF'
simple-triangle-desktop|pisco pipelines 1|ok
simple-triangle-desktop|pisco d3d9 pipelines 1 37 49 36 172|only base/windows-x86's d3d9 library reads
doom|pisco pipelines 1|ok
doom|pisco d3d9 pipelines 1 37 49 36 172|only base/windows-x86's d3d9 library reads
daggerfall|pisco pipelines 1|base/dos sends none
daggerfall|pisco d3d9 pipelines 1 37 49 36 172|only base/windows-x86's d3d9 library reads
EOF
# a DOS app's sound card (run.blaster): the settings of a Sound Blaster 16, or refused; on another base, no key
while IFS='|' read -r app value want; do
  sed "s/^exe = .*/&\nblaster = \"$value\"/" recipes/$app/recipe.toml > $T/recipe.toml
  out=$($P recipe $T --json 2>&1); ok=$?
  if [ "$want" = ok ]; then [ $ok = 0 ] || { echo "$app: blaster = \"$value\" refused: $out"; fail=1; }
  elif [ $ok = 0 ]; then echo "$app: accepted, and must not be: blaster = \"$value\""; fail=1
  elif ! echo "$out" | grep -q -- "$want"; then echo "$app: blaster = \"$value\": refused, but the message does not say $want: $out"; fail=1; fi
done <<'EOF'
daggerfall|A220 I7 D1 H5 T6|ok
daggerfall|A240 I10 D3 H7 T6|ok
daggerfall|A220 I5 D1 T4|a Sound Blaster 16
daggerfall|A220 I9 D1 H5 T6|a Sound Blaster 16
daggerfall|a220 i7 d1 h5 t6|a Sound Blaster 16
tag|A220 I7 D1 H5 T6|blaster: not a key of windows
EOF
[ $fail = 0 ] && echo "the spec's lists are pisco's ($(echo "$keys" | wc -l) names); $n recipes read; $bad wrong recipes refused, each saying why; $records records of pipelines taken or refused by the recipe's base and libraries; $sessions sessions read"
exit $fail
