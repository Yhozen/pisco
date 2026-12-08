#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/clang-wasm/logging-sdk.sh <folder> <log folder>: a wasi-sdk at <folder> that is wasi-sdk 34 (WASI_SDK, default
# ~/tools/wasi-sdk-34.0-<os-cpu>) but for its clang, which writes each command it is given to a file of <log folder>
# (the folder it ran in, then its arguments, each NUL-ended) and runs wasi-sdk's own clang (by its path: the same clang.cfg, headers and
# programs). A build with WASI_SDK=<folder> is the same build; tools/clang-wasm/check.sh then runs its commands again
# with the module of tools/build-clang-wasm.sh.
set -euo pipefail
case "$(uname -s)-$(uname -m)" in Darwin-arm64) HOST=arm64-macos ;; Darwin-*) HOST=x86_64-macos ;; *-aarch64|*-arm64) HOST=arm64-linux ;; *) HOST=x86_64-linux ;; esac
W=$(realpath "${WASI_SDK:-$HOME/tools/wasi-sdk-34.0-$HOST}")
mkdir -p "$1/bin" "$2"; dst=$(realpath "$1"); log=$(realpath "$2")
for e in "$W"/*; do [ "$(basename "$e")" = bin ] || ln -sfn "$e" "$dst/"; done
for e in "$W"/bin/*; do ln -sfn "$e" "$dst/bin/"; done
rm -f "$dst/bin/clang"
cat > "$dst/bin/clang" <<EOF
#!/bin/bash
printf '%s\0' "\$PWD" "\$@" > "\$(mktemp "$log/cmd.XXXXXXXX")"
exec "$W/bin/clang" "\$@"
EOF
chmod +x "$dst/bin/clang"
echo "$dst: wasi-sdk 34 whose clang logs to $log"
