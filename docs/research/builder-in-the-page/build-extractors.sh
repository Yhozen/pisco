#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# build-extractors.sh <out dir>: innoextract 1.9 and cabextract 1.11 built for wasm32-wasip1 with wasi-sdk, as the
# experiment of docs/research/builder-in-the-page.md ran them (page.mjs's extract step, or Node's WASI). Each source
# is fetched by URL and checked by its sha256 into <out dir>/src; nothing of it is kept in the repository.
# innoextract needs zlib, bzip2, liblzma and Boost (filesystem, iostreams, program_options), built here too, and
# C++ exceptions: WebAssembly's exception handling, its newer instructions (exnref) throughout, as wasi-sdk's libc++
# has them (a mix of the two fails to compile in Chrome; Node accepts it).
# Writes <out dir>/innoextract.wasm and <out dir>/cabextract.wasm. Environment: WASI_SDK, JOBS.
set -euo pipefail
out=$(mkdir -p "$1" && cd "$1" && pwd); S=${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-x86_64-linux}; J=${JOBS:-4}
TC=$S/share/cmake/wasi-sdk-p1.cmake; P=$out/prefix; mkdir -p "$out/src" "$P/lib" "$P/include"
fetch() {   # url sha256
  local f=$out/src/$(basename "$1")
  [ -f "$f" ] || curl -sSL --fail -o "$f" "$1"
  echo "$2  $f" | sha256sum -c --quiet - || { echo "build-extractors.sh: $f is not the expected file" >&2; exit 1; }
  tar xf "$f" -C "$out/src"
}
fetch https://www.cabextract.org.uk/cabextract-1.11.tar.gz b5546db1155e4c718ff3d4b278573604f30dd64c3c5bfd4657cd089b823a3ac6
fetch https://github.com/dscharrer/innoextract/releases/download/1.9/innoextract-1.9.tar.gz 6344a69fc1ed847d4ed3e272e0da5998948c6b828cb7af39c6321aba6cf88126
fetch https://github.com/boostorg/boost/releases/download/boost-1.86.0/boost-1.86.0-cmake.tar.xz 2c5ec5edcdff47ff55e27ed9560b0a0b94b07bd07ed9928b476150e16b0efc57
fetch https://github.com/tukaani-project/xz/releases/download/v5.6.3/xz-5.6.3.tar.gz b1d45295d3f71f25a4c9101bd7c8d16cb56348bbef3bbc738da0351e17c73317
fetch https://github.com/madler/zlib/releases/download/v1.3.1/zlib-1.3.1.tar.gz 9a93b2b7dfdac77ceba5a558a580e74667dd6fede4585b91eefb60f03b72df23
fetch https://sourceware.org/pub/bzip2/bzip2-1.0.8.tar.gz ab5a03176ee106d3f0fa90e381da478ddae405918153cca248e682cd0c4a2269
cd "$out"

# cabextract: its own configure, no change to its sources
mkdir -p cab && (cd cab && CC="$S/bin/clang --target=wasm32-wasip1 --sysroot=$S/share/wasi-sysroot" CFLAGS="-O2 -D_WASI_EMULATED_PROCESS_CLOCKS" \
  LDFLAGS="-lwasi-emulated-process-clocks" ../src/cabextract-1.11/configure --host=wasm32-wasi --disable-dependency-tracking > configure.log && make -j"$J" > make.log)
cp cab/cabextract cabextract.wasm

# zlib, bzip2, liblzma (no threads)
cmake -S src/zlib-1.3.1 -B zlib -DCMAKE_TOOLCHAIN_FILE="$TC" -DWASI_SDK_PREFIX="$S" -DCMAKE_BUILD_TYPE=Release > zlib.log
cmake --build zlib -j"$J" --target zlibstatic >> zlib.log
cp zlib/libzlibstatic.a "$P/lib/libz.a"; cp src/zlib-1.3.1/zlib.h zlib/zconf.h "$P/include/"
for f in blocksort huffman crctable randtable compress decompress bzlib; do "$S/bin/clang" --target=wasm32-wasip1 -O2 -c "src/bzip2-1.0.8/$f.c" -o "bz_$f.o"; done
"$S/bin/llvm-ar" rcs "$P/lib/libbz2.a" bz_*.o; cp src/bzip2-1.0.8/bzlib.h "$P/include/"
cmake -S src/xz-5.6.3 -B xz -DCMAKE_TOOLCHAIN_FILE="$TC" -DWASI_SDK_PREFIX="$S" -DCMAKE_BUILD_TYPE=Release -DENABLE_THREADS=OFF -DENABLE_NLS=OFF -DBUILD_SHARED_LIBS=OFF > xz.log
cmake --build xz -j"$J" --target liblzma >> xz.log
cp xz/liblzma.a "$P/lib/"; cp -r src/xz-5.6.3/src/liblzma/api/lzma* "$P/include/"

# Boost's compiled libraries innoextract links
EH="-fwasm-exceptions -mllvm -wasm-use-legacy-eh=false"; EMU="-D_WASI_EMULATED_SIGNAL -D_WASI_EMULATED_PROCESS_CLOCKS -D_WASI_EMULATED_MMAN"
cmake -S src/boost-1.86.0 -B boost -DCMAKE_TOOLCHAIN_FILE="$TC" -DWASI_SDK_PREFIX="$S" -DCMAKE_BUILD_TYPE=Release -DBUILD_SHARED_LIBS=OFF \
  -DBOOST_INCLUDE_LIBRARIES="filesystem;iostreams;program_options;date_time;system" -DBOOST_IOSTREAMS_ENABLE_ZSTD=OFF -DBOOST_IOSTREAMS_ENABLE_LZMA=OFF \
  -DZLIB_ROOT="$P" -DBZIP2_INCLUDE_DIR="$P/include" -DBZIP2_LIBRARIES="$P/lib/libbz2.a" -DCMAKE_CXX_FLAGS="$EH $EMU" -DCMAKE_C_FLAGS="$EMU" > boost.log 2>&1
cmake --build boost -j"$J" --target boost_filesystem boost_iostreams boost_program_options >> boost.log

# innoextract: its two generated files written for WASI (no iconv, no processes; utimensat), its sources compiled as they
# are, with two things WASI lacks answered from outside them: tzset (nothing to do: UTC) and system (fails)
I=src/innoextract-1.9; mkdir -p inno/gen inno/o
{ echo '#ifndef INNOEXTRACT_CONFIGURE_HPP'; echo '#define INNOEXTRACT_CONFIGURE_HPP'
  for k in ISATTY TIMEGM GMTIME_R UTIMENSAT AT_FDCWD BUILTIN_BSWAP16 BUILTIN_BSWAP32 BUILTIN_BSWAP64 ALIGNOF STD_UNIQUE_PTR ARC4 LZMA BUILTIN_CONV; do echo "#define INNOEXTRACT_HAVE_$k 1"; done
  for k in IOCTL DYNAMIC_UTIMENSAT UTIMES DLSYM BSWAP_16 BSWAP_32 BSWAP_64 STD_CODECVT_UTF8_UTF16 ICONV WIN32_CONV POSIX_SPAWNP UNISTD_ENVIRON FORK EXECVP WAITPID; do echo "#define INNOEXTRACT_HAVE_$k 0"; done
  echo '#endif'; } > inno/gen/configure.hpp
cat > inno/gen/release.cpp <<'EOF'
#include "release.hpp"
const char innoextract_name[] = "innoextract";
const char innoextract_version[] = "1.9 (wasm32-wasip1)";
const char innosetup_versions[] = "Inno Setup 1.2.10 to 6.0.5";
const char innoextract_bugs[] = "https://innoextract.constexpr.org/issues";
const char innoextract_copyright[] = "Copyright (C) 2011-2020 Daniel Scharrer";
const char innoextract_license[] = "zlib license";
EOF
echo 'int system(const char *c) { (void)c; return -1; }' > inno/gen/nosystem.c
BI=$(for d in src/boost-1.86.0/libs/*/include src/boost-1.86.0/libs/numeric/*/include; do printf -- '-I%s ' "$d"; done)
CX="$S/bin/clang++ --target=wasm32-wasip1 -O2 $EH -std=c++17 $EMU -Iinno/gen -I$I/src -I$P/include $BI -Wno-everything -include boost/filesystem/directory.hpp -Dtzset()=((void)0)"
ls $I/src/{cli,crypto,loader,setup,stream,util}/*.cpp inno/gen/release.cpp | grep -v util/windows.cpp | xargs -P "$J" -I{} sh -c '$0 -c "{}" -o "inno/o/$(echo "{}" | tr / _).o"' "$CX"
"$S/bin/clang" --target=wasm32-wasip1 -O2 -c inno/gen/nosystem.c -o inno/o/nosystem.o
B=boost/stage/lib
"$S/bin/clang++" --target=wasm32-wasip1 $EH -o innoextract.wasm inno/o/*.o $B/libboost_iostreams.a $B/libboost_filesystem.a $B/libboost_program_options.a \
  $B/libboost_container.a $B/libboost_atomic.a "$P/lib/liblzma.a" "$P/lib/libz.a" "$P/lib/libbz2.a" \
  -lwasi-emulated-signal -lwasi-emulated-process-clocks -lwasi-emulated-mman -lunwind -Wl,-z,stack-size=8388608 -Wl,--strip-all
ls -l innoextract.wasm cabextract.wasm
