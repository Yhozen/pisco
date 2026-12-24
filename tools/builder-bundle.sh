#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/builder-bundle.sh <out> [<app>...]: the bundle the builder in a page reads (web/builder/,
# docs/building-in-the-page.md#the-bundle), for development: under <out>, as the site will publish it,
#   play/<v>/builder.json      pisco's version, clang's --version line, and each part by its sha256 and size
#   files/sha256/<hex>         each part:
#     pisco, lifter            pisco.wasm and lifter.wasm (target/wasm32-wasip1/release; built here if missing)
#     kit                      a tar of the kit's bases/, rt/, apis/i686/, kit.json and recipes/<app>/ for each app,
#                              as they are in this checkout (default: the apps a page builds, `node tools/in-tab.mjs`,
#                              and hello32, the tests' fixture), made by `pisco kit`
#     sysroot                  the C part of wasi-sdk 34's wasm32-wasip1-threads sysroot, as a tar of wasi-sdk's
#                              own paths: wasi-libc's headers, crt1-command.o, libc.a, libm.a, libpthread.a,
#                              libsetjmp.a, and compiler-rt's builtins; with clang-wasm also bin/clang.cfg and clang's
#                              own headers (lib/clang/23/include), which it reads as wasi-sdk's clang does
#   and the compiler, as COMPILER says (default clang-wasm; builder.json's `compiler`):
#     clang-wasm: clang        clang and lld from wasi-sdk 34's LLVM, one module (tools/build-clang-wasm.sh, BP4):
#                              CLANG_WASM, or tools/setup-toolchain.sh clang-wasm's, checked by packaging/toolchain.lock
#     yowasp: clang.js, clang.core, clang.core2, clang.core3, clang.core4
#                              YoWASP's clang and lld (@yowasp/clang, npm): its bundle.js and its four modules
#             clang.resources  clang's own headers from YoWASP's resources (a tar of include/*.h: the rest of its
#                              resources, wasi-libc for wasip1 and libc++, are not used)
#     licenses                 a tar of the licences of what the parts carry of others', <who>/<file>: wasi-libc's,
#                              compiler-rt's, and the compiler's: clang-wasm's, LLVM 895aa2c's for clang, lld and the
#                              libc++ and libc++abi linked into it; YoWASP's, its package's and LLVM's for clang and lld
# The npm package is fetched from the registry and checked by its sha256 (below). <v> is pisco's version.
# Environment: COMPILER (clang-wasm or yowasp), CLANG_WASM, WASI_SDK (default ~/tools/wasi-sdk-34.0-<host>), MINGW
# (llvm-mingw, for the kit's apis/i686), NPM_CACHE (where the package is kept, default out/npm-cache), TOOLS
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd)
out=${1:?usage: tools/builder-bundle.sh <out> [<app>...]}; shift
if [ $# -gt 0 ]; then apps=("$@"); else apps=(hello32 $(node "$root/tools/in-tab.mjs")) || exit 1; fi
case "$(uname -s)-$(uname -m)" in Linux-x86_64) host=x86_64-linux;; Linux-aarch64) host=arm64-linux;; Darwin-arm64) host=arm64-macos;; *) host=x86_64-macos;; esac
S=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$host}
[ -x "$S/bin/clang" ] || { echo "builder-bundle: no wasi-sdk 34 at $S (tools/setup-toolchain.sh wasi)"; exit 1; }
tar=tar; if ! tar --version 2>/dev/null | grep -q GNU; then tar=gtar; fi   # GNU tar: --sort, --mtime

COMPILER=${COMPILER:-clang-wasm}
cache=${NPM_CACHE:-$root/out/npm-cache}; mkdir -p "$cache"
case $COMPILER in
  clang-wasm)
    # the module, by packaging/toolchain.lock (tools/setup-toolchain.sh clang-wasm fetches it)
    lk() { awk -v t="[clang-wasm]" -v k="$1" -v f="$2" '$0 == t {on = 1; next} /^\[/ {on = 0}
      on && $1 == k { if (match($0, f " = \"[^\"]*\"")) { v = substr($0, RSTART, RLENGTH); sub(/^[^"]*"/, "", v); sub(/"$/, "", v); print v; exit } }' "$root/packaging/toolchain.lock"; }
    url=$(lk wasm32-wasip1 url)
    CW=${CLANG_WASM:-${TOOLS:-$HOME/tools}/$(lk wasm32-wasip1 dir)/${url##*/}}
    [ -f "$CW" ] || { echo "builder-bundle: no clang-wasm at $CW (tools/setup-toolchain.sh clang-wasm, or CLANG_WASM)"; exit 1; }
    [ -n "${CLANG_WASM:-}" ] || echo "$(lk wasm32-wasip1 sha256)  $CW" | sha256sum -c --status || { echo "builder-bundle: $CW is not packaging/toolchain.lock's clang-wasm"; exit 1; } ;;
  yowasp)
    # YoWASP's clang, pinned
    YOWASP=22.0.0-git20695-13 YOWASP_SHA=1fb5582be2ef27b0d2452ea5972b59bbc64b6cbbf99c33c4ac3510c60f3f56d6
    tgz=$cache/yowasp-clang-$YOWASP.tgz
    if [ ! -f "$tgz" ] || ! echo "$YOWASP_SHA  $tgz" | sha256sum -c --status; then
      curl -fsSL --retry 5 --retry-all-errors --connect-timeout 30 -o "$tgz.part" "https://registry.npmjs.org/@yowasp/clang/-/clang-$YOWASP.tgz"
      echo "$YOWASP_SHA  $tgz.part" | sha256sum -c --status || { echo "builder-bundle: @yowasp/clang $YOWASP: not the sha256 pinned here"; rm -f "$tgz.part"; exit 1; }
      mv "$tgz.part" "$tgz"
    fi ;;
  *) echo "builder-bundle: COMPILER=$COMPILER: clang-wasm or yowasp"; exit 1 ;;
esac

# pisco and the lifter for WebAssembly, and the native pisco that makes the kit
cd "$root"
cargo build -q --release --locked -p pisco -p pisco-lifter
cargo build -q --release --locked --target wasm32-wasip1 -p pisco -p pisco-lifter
v=$(sed -n 's/^version *= *"\(.*\)"/\1/p' crates/pisco/Cargo.toml | head -1)

work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
mkdir -p "$work/parts" "$work/y"
# (the same bytes whatever the umask: --mode)
T=("$tar" --sort=name --owner=0 --group=0 --numeric-owner --mtime=@0 --mode=u+rwX,go=rX --format=gnu)
# the kit: what pisco page reads
target/release/pisco kit "$work/kit" > /dev/null
for a in "${apps[@]}"; do [ -f "recipes/$a/recipe.toml" ] || { echo "builder-bundle: no recipe $a"; exit 1; }; mkdir -p "$work/kit/recipes"; cp -r "recipes/$a" "$work/kit/recipes/"; done
(cd "$work/kit" && "${T[@]}" -cf "$work/parts/kit" bases rt apis/i686 kit.json recipes)
# the sysroot's C part, at wasi-sdk's own paths
L=share/wasi-sysroot/lib/wasm32-wasip1-threads I=share/wasi-sysroot/include/wasm32-wasip1-threads
B=$(cd "$S" && ls -d lib/clang/*/lib/wasm32-unknown-wasip1-threads/libclang_rt.builtins.a | head -1)
more=(); [ "$COMPILER" = clang-wasm ] && more=(bin/clang.cfg "$(dirname "$(dirname "$(dirname "$B")")")/include")
(cd "$S" && "${T[@]}" -cf "$work/parts/sysroot" --exclude="$I/eh" --exclude="$I/noeh" --exclude="$I/c++" "$I" "$L/crt1-command.o" "$L/libc.a" "$L/libm.a" "$L/libpthread.a" "$L/libsetjmp.a" "$B" "${more[@]}")
if [ "$COMPILER" = clang-wasm ]; then cp "$CW" "$work/parts/clang"; else
# YoWASP's files, and clang's own headers out of its resources (each folder before its files, as its reader needs)
"$tar" -xzf "$tgz" -C "$work/y"
G=$work/y/package/gen
cp "$G/bundle.js" "$work/parts/clang.js"
cp "$G/llvm.core.wasm" "$work/parts/clang.core"; cp "$G/llvm.core2.wasm" "$work/parts/clang.core2"
cp "$G/llvm.core3.wasm" "$work/parts/clang.core3"; cp "$G/llvm.core4.wasm" "$work/parts/clang.core4"
node --input-type=module - "$G/llvm-resources.tar" "$work/parts/clang.resources" <<'EOF'
// its entries as they are (header and data): "include" and the files directly in it
import fs from 'node:fs';
const [from, to] = process.argv.slice(2), t = fs.readFileSync(from), keep = [];
const field = (h, a, n) => h.subarray(a, a + n).toString('latin1').replace(/\0.*$/s, '');
for (let at = 0; at + 512 <= t.length;) {
  const h = t.subarray(at, at + 512); if (h.every((b) => b === 0)) break;
  const name = field(h, 0, 100), size = parseInt(field(h, 124, 12).trim() || '0', 8), end = at + 512 + Math.ceil(size / 512) * 512;
  if (name === 'include' || /^include\/[^/]+\.h$/.test(name)) keep.push(t.subarray(at, end));
  at = end;
}
keep.push(Buffer.alloc(1024)); fs.writeFileSync(to, Buffer.concat(keep));
EOF
fi
cp target/wasm32-wasip1/release/pisco.wasm "$work/parts/pisco"; cp target/wasm32-wasip1/release/lifter.wasm "$work/parts/lifter"
# the licences of what the bundle carries of others' (THIRD_PARTY.md), a tar of <who>/<file>: each fetched once from
# its source at the commit the part is built from, and checked by its sha256. The sysroot's, then the compiler's
# (clang-wasm's: LLVM's at 895aa2c for clang, lld, and the libc++ and libc++abi of wasi-sdk's sysroot linked into it;
# YoWASP's: its package's LICENSE.txt and README, which says the package's licence, and LLVM's for clang and lld)
mkdir -p "$cache/licenses"
W=2e6fb9d8ee0cdf9e431fbcabe8af3115de000a13 LLVM=895aa2c896ada719451be2e3673c83da8ddf1141   # wasi-sdk 34's wasi-libc, LLVM
YC=91e0dd6e5e509323a3f781213ce385cc79e8514b YL=a8982d303c49a9e9f0ec66fd2ab6de2180f58ccc       # YoWASP's clang, its LLVM
while read -r to sha url; do
  [ -n "$to" ] || continue
  f=$cache/licenses/$sha
  if [ ! -f "$f" ] || ! echo "$sha  $f" | sha256sum -c --status; then
    # (the server refuses now and then with 429, too many requests: twice in one day in CI)
    curl -fsSL --retry 7 --retry-all-errors --connect-timeout 30 -o "$f.part" "$url"
    echo "$sha  $f.part" | sha256sum -c --status || { echo "builder-bundle: $url: not the sha256 pinned here"; rm -f "$f.part"; exit 1; }
    mv "$f.part" "$f"
  fi
  mkdir -p "$work/licenses/$(dirname "$to")"; cp "$f" "$work/licenses/$to"
done <<LICENSES
wasi-libc/LICENSE 2711a8b5a5cdfef0e639f96c1aca12ae23d7d64a02d0507f1bdf14d2b27bbc3a https://raw.githubusercontent.com/WebAssembly/wasi-libc/$W/LICENSE
wasi-libc/LICENSE-APACHE a60eea817514531668d7e00765731449fe14d059d3249e0bc93b36de45f759f2 https://raw.githubusercontent.com/WebAssembly/wasi-libc/$W/LICENSE-APACHE
wasi-libc/LICENSE-APACHE-LLVM 268872b9816f90fd8e85db5a28d33f8150ebb8dd016653fb39ef1f94f2686bc5 https://raw.githubusercontent.com/WebAssembly/wasi-libc/$W/LICENSE-APACHE-LLVM
wasi-libc/LICENSE-MIT 23f18e03dc49df91622fe2a76176497404e46ced8a715d9d2b67a7446571cca3 https://raw.githubusercontent.com/WebAssembly/wasi-libc/$W/LICENSE-MIT
wasi-libc/cloudlibc-LICENSE c8b789cf5a746611e6300a0cc7750dbf92b61912a709d04e639245f7290656d0 https://raw.githubusercontent.com/WebAssembly/wasi-libc/$W/libc-bottom-half/cloudlibc/LICENSE
wasi-libc/musl-COPYRIGHT b870108ec5e7790e9f9919064f1b9421d62d5f9b0e6c230c6adf7ea2da62e97b https://raw.githubusercontent.com/WebAssembly/wasi-libc/$W/libc-top-half/musl/COPYRIGHT
compiler-rt/LICENSE.TXT 1a8f1058753f1ba890de984e48f0242a3a5c29a6a8f2ed9fd813f36985387e8d https://raw.githubusercontent.com/llvm/llvm-project/$LLVM/compiler-rt/LICENSE.TXT
$(if [ "$COMPILER" = clang-wasm ]; then cat <<CW
llvm/LICENSE.TXT 8d85c1057d742e597985c7d4e6320b015a9139385cff4cbae06ffc0ebe89afee https://raw.githubusercontent.com/llvm/llvm-project/$LLVM/llvm/LICENSE.TXT
llvm/clang-LICENSE.TXT ebcd9bbf783a73d05c53ba4d586b8d5813dcdf3bbec50265860ccc885e606f47 https://raw.githubusercontent.com/llvm/llvm-project/$LLVM/clang/LICENSE.TXT
llvm/lld-LICENSE.TXT f7891568956e34643eb6a0db1462db30820d40d7266e2a78063f2fe233ece5a0 https://raw.githubusercontent.com/llvm/llvm-project/$LLVM/lld/LICENSE.TXT
llvm/libcxx-LICENSE.TXT 539dd7aed86e8a4f12cbdd0e6c50c189c7d74847e4fecc64ce2c6ee3a01da38b https://raw.githubusercontent.com/llvm/llvm-project/$LLVM/libcxx/LICENSE.TXT
llvm/libcxxabi-LICENSE.TXT e2b35be49f7284a45b7baca8fc7b3ab7440e7902392b2528a457816b5bb2a15c https://raw.githubusercontent.com/llvm/llvm-project/$LLVM/libcxxabi/LICENSE.TXT
CW
else cat <<YW
yowasp-clang/LICENSE.txt 65c6633c2c9effa87f95bfe794d5da07bd3faab2814e4a0a15883e28ec4e543f https://raw.githubusercontent.com/YoWASP/clang/$YC/LICENSE.txt
llvm/LICENSE.TXT 8d85c1057d742e597985c7d4e6320b015a9139385cff4cbae06ffc0ebe89afee https://codeberg.org/YoWASP/llvm-project/raw/commit/$YL/llvm/LICENSE.TXT
llvm/clang-LICENSE.TXT ebcd9bbf783a73d05c53ba4d586b8d5813dcdf3bbec50265860ccc885e606f47 https://codeberg.org/YoWASP/llvm-project/raw/commit/$YL/clang/LICENSE.TXT
llvm/lld-LICENSE.TXT f7891568956e34643eb6a0db1462db30820d40d7266e2a78063f2fe233ece5a0 https://codeberg.org/YoWASP/llvm-project/raw/commit/$YL/lld/LICENSE.TXT
YW
fi)
LICENSES
[ "$COMPILER" = yowasp ] && cp "$work/y/package/README.md" "$work/licenses/yowasp-clang/README.md"
(cd "$work/licenses" && "${T[@]}" -cf "$work/parts/licenses" .)

# clang's --version line (in every lift key and in the image's config), then builder.json and the blobs
mkdir -p "$out/files/sha256" "$out/play/$v"
node --input-type=module - "$work" "$out" "$v" "${apps[*]}" "$COMPILER" "$S" <<'EOF'
import fs from 'node:fs'; import path from 'node:path'; import crypto from 'node:crypto'; import { spawnSync } from 'node:child_process';
const [work, out, v, apps, compiler, sdk] = process.argv.slice(2);
const said = [];
if (compiler === 'clang-wasm') said.push(Buffer.from(spawnSync(process.execPath, [path.join(process.cwd(), 'tools/clang-wasm/run.mjs'), path.join(work, 'parts/clang'), path.join(sdk, 'bin/clang'), '--version']).stdout));
else { const { runLLVM } = await import(path.join(work, 'y/package/gen/bundle.js')); await runLLVM(['clang', '--version'], {}, { stdout: (b) => b && said.push(Buffer.from(b)), stderr: () => {}, fetchProgress: () => {} }); }
const parts = {};
for (const name of compiler === 'clang-wasm' ? ['pisco', 'lifter', 'kit', 'sysroot', 'clang', 'licenses'] : ['pisco', 'lifter', 'kit', 'sysroot', 'clang.js', 'clang.core', 'clang.core2', 'clang.core3', 'clang.core4', 'clang.resources', 'licenses']) {
  const b = fs.readFileSync(path.join(work, 'parts', name)), h = crypto.createHash('sha256').update(b).digest('hex');
  const f = path.join(out, 'files/sha256', h); if (!fs.existsSync(f)) fs.writeFileSync(f, b);
  parts[name] = { sha256: h, size: b.length };
}
const { parseToml } = await import(path.join(process.cwd(), 'tools/toml.mjs'));
const recipe = (a) => parseToml(fs.readFileSync(path.join('recipes', a, 'recipe.toml'), 'utf8'), a);
const json = { schema: 1, pisco: v, ...(compiler === 'clang-wasm' ? { compiler } : {}), clang_version: Buffer.concat(said).toString().split('\n')[0],
  apps: apps.split(' ').map((a) => ({ name: a, inputs: (recipe(a).input || []).map((i) => ({ id: i.id, sha256: [].concat(i.sha256 ?? []) })) })), parts };
fs.writeFileSync(path.join(out, 'play', v, 'builder.json'), JSON.stringify(json, null, 1) + '\n');
const mb = (n) => (n / 1e6).toFixed(1);
console.log(`${out}/play/${v}/builder.json: ${Object.entries(parts).map(([k, p]) => `${k} ${mb(p.size)} MB`).join(', ')}; ${mb(Object.values(parts).reduce((n, p) => n + p.size, 0))} MB in all`);
EOF
