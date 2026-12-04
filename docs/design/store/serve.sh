#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# The store's mocks, served with real PISCO apps beside them: docs/design/store/serve.sh [port]
# Needs pisco 0.2.0 and Node 24. Without pisco, it says how to install it (one line). The first time it installs the
# seven apps that run from a link (about 135 MB, in ~/.pisco), then serves, with the headers shared memory needs:
#   /store/      the mocks (this folder)
#   /browser/    the page that runs an app, as pisco 0.2.0's kit has it (serve.mjs, beside this file)
#   /files/<n>/  doom, fastfetch, neofetch, cowsay, hello32, hello64, linux-hello
# Open http://127.0.0.1:<port>/store/ in Chrome. Ctrl-C stops it.
set -e
port=${1:-8765}
home=${PISCO_HOME:-$HOME/.pisco}
here=$(cd "$(dirname "$0")" && pwd)
command -v node >/dev/null || { echo "serve.sh: needs Node 24 (https://nodejs.org)"; exit 1; }
if ! command -v pisco >/dev/null && [ -x "$home/bin/pisco" ]; then PATH="$home/bin:$PATH"; fi
command -v pisco >/dev/null || { echo "serve.sh: needs pisco 0.2.0: curl -fsSL https://github.com/Yhozen/pisco/releases/download/v0.2.0/install.sh | sh"; exit 1; }
kit="$home/kit/0.2.0"
[ -f "$kit/tools/serve.mjs" ] || { echo "serve.sh: no pisco 0.2.0 kit in $kit (the mocks are made for its page)"; exit 1; }
apps="doom fastfetch neofetch cowsay hello32 hello64 linux-hello"
for a in $apps; do [ -d "$home/apps/$a" ] || pisco install "$a"; done
set --; for a in $apps; do set -- "$@" "$home/apps/$a"; done
exec node "$here/serve.mjs" "$port" "$kit" "$@"
