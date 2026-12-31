#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# setup-toolchain.sh [step...]: installs what the builds and tests need, outside the repository.
# Steps (default: all of them); a step whose result exists is skipped:
#   wasi   wasi-sdk 34 in ~/tools                          tools/build-app.sh
#   mingw  llvm-mingw 20261117 in ~/tools                  fixtures cxx, dll, doom, hello32, x87
#   rust   the Windows targets of the Rust fixtures
#   naga   naga-cli (cargo install)                        tools/shader-prep.mjs, checks of generated WGSL
#   dxil   dxil-spirv in ~/scratch/deps, target/dxil2spv   tools/shader-prep.mjs
#   spirv  SPIRV-Tools 2026.4 (spirv-opt) in ~/tools/spirv-tools-2026.4, built from its source and the SPIRV-Headers it
#          names (needs a C++ compiler and python3; cmake and ninja from PyPI when missing; a few minutes). Skipped when
#          the PATH has a spirv-opt of that release (macOS: brew install spirv-tools)   tools/shader-prep.mjs: SPIR-V
#   wine   portable Wine in ~/opt                          tools/oracle-wine, and dxc below
#   dxc    Microsoft's dxc in ~/tools/dxc                  fixtures/doom (its Linux build needs glibc 2.38,
#                                                          so the Windows build runs under Wine)
#   dxc-linux  Microsoft's dxc for Linux in ~/tools/dxc-linux  fixtures/doom where glibc is 2.38 or later (DXC=<it>/bin/dxc):
#                                                          a GitHub runner (tools/publish.sh)
#   dxc-macos  the same release of dxc for a Mac, which Microsoft does not publish: built from its source at the release's
#          commit, in ~/tools/dxc-macos (needs cmake, ninja and the command line tools; about 2 GB while it builds)
#                                                          tools/hlsl-prep.mjs, fixtures/doom
#   upx    UPX in ~/tools/upx                              tools/oracle-wine: unpacking a packed DLL before +snoop
#   reuse  the REUSE tool in ~/tools/reuse-venv             `reuse lint`: every file has a licence (LICENSING.md)
#   stella Stella, through Farama's ale-py 0.12.1, in ~/tools/ale-venv   tools/oracle-stella: the Atari 2600's oracle
#   atari800  atari800 5.2.0 built as libatari800, in ~/tools/atari800      tools/oracle-atari800: the Atari 800XL's oracle
#          (needs cc, make, zlib's and libpng's headers)
#   innoextract  innoextract 1.9 in ~/tools/innoextract     to compare pisco's own reading of an `innosetup` step with
#                                                          innoextract's (its static Linux build); pisco needs it not
#   cabextract  cabextract 1.11 in ~/tools/cabextract       to compare pisco's reading of a `cab` step with cabextract's
#                                                          (built from its source; needs cc and make); pisco needs it not
#   linux-headers  the Linux kernel's headers (Alpine 3.20's linux-headers 6.6 and, for <drm/...>, its libdrm-dev, each
#          checked by sha256) in ~/tools/linux-headers-6.6-r0      tools/build-fastfetch.sh, tools/build-neofetch.sh
#   wasm64 wasi-libc and compiler-rt's builtins for wasm64 in ~/tools/wasm64-sysroot-34.1, built from their sources
#          (tools/wasm64/build-sysroot.sh; cmake 3.26 and ninja, from PyPI if older; 2 minutes)   tools/build-app.sh
#                                                          WIDTH=wasm64: guest memory past 4 GiB (docs/memory.md)
#   musl   musl 1.2.5 in ~/tools/musl-1.2.5                fixtures/linux-hello, tools/build-fastfetch.sh: Linux apps are
#                                                          linked statically with it (built from its source, checked
#                                                          by sha256; needs gcc and make)
#   hermes  Hermes hermes-v260318099.0.5 (its compiler for this machine, its VM for WebAssembly), JSI and Yoga 3.2.1, built from their
#          sources in ~/tools/hermes-<version> (tools/hermes/build.sh; needs cmake, ninja and a C++ compiler; about
#          20 minutes)                                     pisco build of a React Native app (base/react-native)
#   dotnet  the .NET 8 SDK 8.0.428 (Linux x86-64) in ~/tools/dotnet   tests/run.sh dotnet, tools/build-dotnet-standins.sh: the
#          C# compiler. pisco build of a .NET app (base/dotnet) does not need it
#   bun    Bun 1.4.5 for this machine in ~/tools/bun-1.4.5-<os-cpu>, and its licence notice  tools/build-host.sh: the
#          experimental run host
#   clang-wasm  clang and lld for WebAssembly (wasm32-wasip1), one module built from wasi-sdk 34's LLVM by
#          tools/build-clang-wasm.sh, in ~/tools/clang-wasm-<sha>     the page's builder (docs/building-in-the-page.md),
#                                                          tools/clang-wasm/check.sh
#   wasi-archive  wasi-sdk's archive itself, kept in ~/tools/archives          tests/store.sh, which serves it to pisco
#   bun-all  Bun 1.4.5 for each of the four machines a release is for   tools/build-host.sh, cross-compiling them on one
#          (needs unzip)
# Environment: TOOLS (default ~/tools), DEPS (default ~/scratch/deps)
# Every archive fetched here is named, with its sha256, in packaging/toolchain.lock (the list pisco reads too), and
# checked before it is used.
set -euo pipefail
root=$(cd "$(dirname "$0")/.." && pwd); T=${TOOLS:-$HOME/tools}; D=${DEPS:-$HOME/scratch/deps}; mkdir -p "$T" "$D"
# lock <tool> <key> [field]: a value of packaging/toolchain.lock (each of its tables is on one line)
lock() { awk -v t="[$1]" -v k="$2" -v f="${3:-}" '$0 == t {on = 1; next} /^\[/ {on = 0}
  on && $1 == k { re = (f == "" ? "= \"[^\"]*\"" : f " = \"[^\"]*\""); if (match($0, re)) { s = substr($0, RSTART, RLENGTH); sub(/^[^"]*"/, "", s); sub(/"$/, "", s); print s; exit } }' "$root/packaging/toolchain.lock"; }
# fetch <tool> <key> <file>: the archive, checked by its sha256; from its mirror, when the lock names one and the
# publisher's URL does not answer
fetch() { local url sum mirror; url=$(lock "$1" "$2" url); sum=$(lock "$1" "$2" sha256); mirror=$(lock "$1" "$2" mirror)
  [ -n "$url" ] && [ -n "$sum" ] || { echo "packaging/toolchain.lock: no $1 $2" >&2; exit 1; }
  echo "fetching $url"
  if [ -z "$mirror" ]; then curl -fsSL --retry 5 --retry-all-errors --connect-timeout 30 -o "$3" "$url"
  elif ! curl -fsSL --retry 1 --retry-all-errors --connect-timeout 15 -o "$3" "$url"; then
    url=$mirror; echo "fetching $url"; curl -fsSL --retry 5 --retry-all-errors --connect-timeout 30 -o "$3" "$url"; fi
  local got; got=$( (command -v sha256sum > /dev/null && sha256sum "$3" || shasum -a 256 "$3") | cut -d' ' -f1)
  [ "$got" = "$sum" ] || { echo "$url: sha256 $got, packaging/toolchain.lock says $sum: refused" >&2; rm -f "$3"; exit 1; }; }
# keep <tool> <key> <file>: the file, kept as it is fetched. One that is there (a cache's, say) is checked again, and
# fetched again when it is not the lock's
keep() { local got
  if [ -f "$3" ]; then
    got=$( (command -v sha256sum > /dev/null && sha256sum "$3" || shasum -a 256 "$3") | cut -d' ' -f1)
    [ "$got" = "$(lock "$1" "$2" sha256)" ] && { echo "have $3"; return; }
    echo "$3: sha256 $got is not packaging/toolchain.lock's: fetched again"
  fi
  mkdir -p "$(dirname "$3")"; fetch "$1" "$2" "$3.part"; mv -f "$3.part" "$3"; }
# untar <tool> <key> [folder under $T]: the archive unpacked, its folder (the lock's dir) put there
untar() { local dir; dir=$(lock "$1" "$2" dir); local to=${3:-$dir}
  [ -d "$T/$to" ] && { echo "have $T/$to"; return; }
  local tmp; tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch "$1" "$2" "$tmp/archive"
  case $(lock "$1" "$2" url) in *.zip) unzip -q "$tmp/archive" -d "$tmp" ;; *) tar -xf "$tmp/archive" -C "$tmp" ;; esac; rm "$tmp/archive"
  if [ "$dir" = . ]; then mv "$tmp" "$T/$to"; else mv "$tmp/$dir" "$T/$to"; rm -rf "$tmp"; fi; }
# this machine, as the lock names it (tools/build-app.sh looks for the same folder of wasi-sdk)
case "$(uname -s)-$(uname -m)" in Darwin-arm64) HOST=arm64-macos ;; Darwin-*) HOST=x86_64-macos ;; *-aarch64|*-arm64) HOST=arm64-linux ;; *) HOST=x86_64-linux ;; esac
DXIL_SPIRV_COMMIT=7c048638ab59bcdbb1c43c19af2c4a057038435f
DXC_COMMIT=01b62ad47db7dee3dd33f90e7339cf9e860b3f93   # the tag v1.9.2609: the release packaging/toolchain.lock names
cores() { getconf _NPROCESSORS_ONLN; }   # (macOS has no nproc)
NAGA_VERSION=30.0.2
. "$root/tools/oracle-wine/env.sh"
for step in ${*:-wasi mingw rust naga spirv dxil wine dxc upx reuse stella atari800 innoextract cabextract musl linux-headers bun}; do case $step in
  bun|bun-all)
    v=$(lock bun version); [ $step = bun ] && machines=$HOST || machines="x86_64-linux arm64-linux x86_64-macos arm64-macos"
    for m in $machines; do untar bun $m bun-$v-$m; chmod +x "$T/bun-$v-$m/bun"; done
    [ -f "$T/bun-$v-LICENSE.md" ] || { fetch bun license "$T/bun-$v-LICENSE.md.part" && mv "$T/bun-$v-LICENSE.md.part" "$T/bun-$v-LICENSE.md"; } ;;
  linux-headers)
    HEADERS=$(lock linux-headers headers dir)
    if [ -d "$T/$HEADERS/include/drm" ]; then echo "have $T/$HEADERS"; else
    tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch linux-headers headers "$tmp/h.apk"; fetch linux-headers drm "$tmp/d.apk"
    mkdir "$tmp/h" "$tmp/d"; tar -xzf "$tmp/h.apk" -C "$tmp/h" usr/include 2> /dev/null; tar -xzf "$tmp/d.apk" -C "$tmp/d" usr/include/libdrm 2> /dev/null   # (an .apk is a gzipped tar)
    rm -rf "$T/$HEADERS"; mkdir -p "$T/$HEADERS"; mv "$tmp/h/usr/include" "$T/$HEADERS/include"; mv "$tmp/d/usr/include/libdrm" "$T/$HEADERS/include/drm"; rm -rf "$tmp"
  fi ;;
  hermes)
    v=$(lock hermes version)
    if [ -f "$T/hermes-$v/lib/libhermesvmlean_a.a" ]; then echo "have $T/hermes-$v"; else
      tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch hermes source "$tmp/hermes.tar.gz"; fetch yoga source "$tmp/yoga.tar.gz"
      WASI_SDK=${WASI_SDK:-$T/$(lock wasi-sdk "$HOST" dir)} "$root/tools/hermes/build.sh" "$tmp/hermes.tar.gz" "$tmp/yoga.tar.gz" "$T/hermes-$v"; rm -rf "$tmp"
    fi ;;
  wasm64)
    if [ -f "$T/wasm64-sysroot-34.1/sysroot/lib/wasm64-wasip1-threads/libc.a" ]; then echo "have $T/wasm64-sysroot-34.1"; else
      tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch wasi-libc source "$tmp/wasi-libc.tar.gz"; fetch llvm-project source "$tmp/llvm.tar.xz"
      WASI_SDK=${WASI_SDK:-$T/$(lock wasi-sdk "$HOST" dir)} "$root/tools/wasm64/build-sysroot.sh" "$tmp/wasi-libc.tar.gz" "$tmp/llvm.tar.xz" "$T/wasm64-sysroot-34.1"; rm -rf "$tmp"
    fi ;;
  musl)
    # for the baseline x86-64 the runtime's virtual CPU is (rt/linux-x64/), whatever gcc defaults to (Ubuntu 26.04's
    # amd64v3 gcc emits AVX2 and MOVBE): musl itself, and musl-gcc's default for what it compiles
    if grep -qs -- -march=x86-64 "$T/musl-1.2.5/bin/musl-gcc"; then echo "have $T/musl-1.2.5"; else
      tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch musl source "$tmp/musl.tar.gz"
      tar -xzf "$tmp/musl.tar.gz" -C "$tmp"
      (cd "$tmp/musl-1.2.5" && CFLAGS="-march=x86-64 -mtune=generic" ./configure --prefix="$T/musl-1.2.5" --disable-shared > /dev/null && make -s -j "$(nproc)" > /dev/null && make -s install > /dev/null); rm -rf "$tmp"
      sed -i 's|" "\$@" -specs|" -march=x86-64 -mtune=generic "$@" -specs|' "$T/musl-1.2.5/bin/musl-gcc"
    fi ;;
  innoextract)
    if [ -x "$T/innoextract/bin/amd64/innoextract" ]; then echo "have $T/innoextract"; else untar innoextract x86_64-linux innoextract; fi ;;
  cabextract)
    if [ -x "$T/cabextract/bin/cabextract" ]; then echo "have $T/cabextract"; else
      tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch cabextract source "$tmp/ce.tar.gz"
      tar -xzf "$tmp/ce.tar.gz" -C "$tmp"; (cd "$tmp/cabextract-1.11" && ./configure -q --prefix="$T/cabextract" && make -s && make -s install); rm -rf "$tmp"
    fi ;;
  upx)   [ -x "$T/upx/upx" ] && echo "have $T/upx" || untar upx x86_64-linux upx ;;
  reuse) [ -x "$T/reuse-venv/bin/reuse" ] && echo "have reuse" || { python3 -m venv "$T/reuse-venv"; "$T/reuse-venv/bin/pip" install -q reuse; } ;;
  atari800) A800_DIR=$T/atari800 "$root/tools/oracle-atari800/setup.sh" ;;
  stella) "$T/ale-venv/bin/python" -c 'import ale_py' 2> /dev/null && echo "have ale-py" || { python3 -m venv "$T/ale-venv"; "$T/ale-venv/bin/pip" install -q ale-py==0.12.1; } ;;
  wasi)  untar wasi-sdk "$HOST" ;;
  wasi-archive) url=$(lock wasi-sdk "$HOST" url); keep wasi-sdk "$HOST" "$T/archives/${url##*/}" ;;
  clang-wasm)
    # (one file for every machine, kept as it is, and its licences beside it)
    dir=$(lock clang-wasm wasm32-wasip1 dir); url=$(lock clang-wasm wasm32-wasip1 url); f=$T/$dir/${url##*/}
    lic=$(lock clang-wasm license url); l=$T/$dir/${lic##*/}
    keep clang-wasm wasm32-wasip1 "$f"; keep clang-wasm license "$l" ;;
  mingw) untar llvm-mingw x86_64-linux ;;
  dxc-linux) [ -x "$T/dxc-linux/bin/dxc" ] && echo "have $T/dxc-linux" || untar dxc x86_64-linux dxc-linux ;;
  rust)  rustup target add x86_64-pc-windows-msvc i686-pc-windows-msvc wasm32-wasip1 ;;
  dotnet) [ -x "$T/dotnet/dotnet" ] && echo "have $T/dotnet" || untar dotnet-sdk x86_64-linux dotnet ;;
  naga)  command -v naga >/dev/null && echo "have naga" || cargo install naga-cli --version "$NAGA_VERSION" --locked ;;
  spirv)
    v=$(lock spirv-tools version); to=$T/spirv-tools-$v
    if [ -x "$to/bin/spirv-opt" ]; then echo "have $to"
    elif command -v spirv-opt > /dev/null && spirv-opt --version | grep -q "SPIRV-Tools v$v "; then echo "have $(command -v spirv-opt) ($v)"
    else
      tmp=$(mktemp -d "$T/.fetch.XXXXXX"); fetch spirv-tools source "$tmp/tools.tar.gz"; fetch spirv-tools headers "$tmp/headers.tar.gz"
      tar -xzf "$tmp/tools.tar.gz" -C "$tmp"; tar -xzf "$tmp/headers.tar.gz" -C "$tmp"
      src=$tmp/$(lock spirv-tools source dir); mv "$tmp/$(lock spirv-tools headers dir)" "$src/external/spirv-headers"
      # (cmake 3.22 or later and ninja: the machine's, or PyPI's in a venv kept beside the build)
      if ! command -v cmake > /dev/null || ! command -v ninja > /dev/null; then
        python3 -m venv "$tmp/venv"; "$tmp/venv/bin/pip" install -q cmake==4.5.1 ninja==1.13.2; PATH=$tmp/venv/bin:$PATH
      fi
      cmake -S "$src" -B "$tmp/build" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$to" -DSPIRV_SKIP_TESTS=ON \
        -DSPIRV_WERROR=OFF -DSPIRV_TOOLS_BUILD_STATIC=ON -DBUILD_SHARED_LIBS=OFF > "$tmp/cmake.log" 2>&1 || { cat "$tmp/cmake.log" >&2; exit 1; }
      ninja -C "$tmp/build" spirv-opt spirv-val spirv-dis > "$tmp/ninja.log" 2>&1 || { tail -30 "$tmp/ninja.log" >&2; exit 1; }
      mkdir -p "$to/bin"; cp "$tmp/build/tools/spirv-opt" "$tmp/build/tools/spirv-val" "$tmp/build/tools/spirv-dis" "$to/bin/"
      cp "$src/LICENSE" "$to/LICENSE"; rm -rf "$tmp"; echo "have $to"
    fi ;;
  dxil)
    case $HOST in *-macos) lib=libdxil-spirv-c-shared.dylib ;; *) lib=libdxil-spirv-c-shared.so ;; esac
    if [ ! -f "$D/dxil-spirv/build/$lib" ]; then
      [ -d "$D/dxil-spirv/.git" ] || git clone -q https://github.com/HansKristian-Work/dxil-spirv "$D/dxil-spirv"
      git -C "$D/dxil-spirv" checkout -q "$DXIL_SPIRV_COMMIT"
      git -C "$D/dxil-spirv" submodule update -q --init --recursive
      cmake -S "$D/dxil-spirv" -B "$D/dxil-spirv/build" -DCMAKE_BUILD_TYPE=Release >/dev/null
      cmake --build "$D/dxil-spirv/build" -j "$(cores)" --target dxil-spirv-c-shared
    fi
    mkdir -p "$root/target"; "$root/tools/dxil-wgsl/build.sh" ;;
  wine)  "$root/tools/oracle-wine/setup.sh" ;;
  dxc)
    if [ ! -f "$T/dxc/bin/x64/dxc.exe" ]; then
      mkdir -p "$T/dxc"; fetch dxc windows "$T/dxc/dxc.zip"; unzip -q -o "$T/dxc/dxc.zip" -d "$T/dxc" || [ $? -eq 1 ]; rm "$T/dxc/dxc.zip"   # 1: a warning (its paths use backslashes)
    fi
    cat > "$T/dxc/dxc" <<WRAP
#!/bin/bash
# dxc: the Windows dxc under Wine. Arguments that are absolute paths get the Z: drive (dxc reads /x as an option).
. "$root/tools/oracle-wine/env.sh"
export WINEPREFIX=\${ORACLE_HOME}/prefix-tools
[ -d "\$WINEPREFIX" ] || { wineboot -i >/dev/null 2>&1; wineserver -w; }
args=(); for a in "\$@"; do case \$a in /*) [ -e "\$(dirname "\$a")" ] && a="Z:\$a" ;; esac; args+=("\$a"); done
exec wine "$T/dxc/bin/x64/dxc.exe" "\${args[@]}"
WRAP
    chmod +x "$T/dxc/dxc"; echo "have $T/dxc/dxc" ;;
  dxc-macos)
    to=$T/dxc-macos
    if [ -x "$to/bin/dxc" ]; then echo "have $to"; else
      case $HOST in *-macos) ;; *) echo "dxc-macos is for a Mac; here: dxc-linux, or dxc (under Wine)" >&2; exit 1 ;; esac
      tmp=$(mktemp -d "$T/.fetch.XXXXXX"); git init -q "$tmp/src"
      git -C "$tmp/src" fetch -q --depth 1 https://github.com/microsoft/DirectXShaderCompiler "$DXC_COMMIT"
      git -C "$tmp/src" checkout -q FETCH_HEAD; git -C "$tmp/src" submodule update -q --init --recursive --depth 1
      # (its cmake files ask for a policy version that cmake 4 no longer has)
      cmake -S "$tmp/src" -B "$tmp/build" -G Ninja -C "$tmp/src/cmake/caches/PredefinedParams.cmake" -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_POLICY_VERSION_MINIMUM=3.5 -DLLVM_INCLUDE_TESTS=OFF -DCLANG_INCLUDE_TESTS=OFF -DHLSL_INCLUDE_TESTS=OFF \
        -DSPIRV_BUILD_TESTS=OFF > "$tmp/cmake.log" 2>&1 || { tail -30 "$tmp/cmake.log" >&2; exit 1; }
      ninja -C "$tmp/build" dxc > "$tmp/ninja.log" 2>&1 || { tail -30 "$tmp/ninja.log" >&2; exit 1; }
      mkdir -p "$to/bin" "$to/lib"; cp "$tmp/build/bin/dxc" "$to/bin/"; cp "$tmp"/build/lib/libdxcompiler*.dylib "$to/lib/"
      cp "$tmp/src/LICENSE.TXT" "$to/"; rm -rf "$tmp"; echo "have $to"
    fi ;;
  *) echo "unknown step: $step" >&2; exit 2 ;;
esac; done
