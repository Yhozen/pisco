#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tools/pre-push-guard.sh: a git pre-push hook of your own. Before a push, tools/guard.mjs checks what is pushed: the
# files of each commit pushed, and the commits the remote does not have yet (the blobs they add, their messages), with
# patterns of your own as well: your name, your machine's folders, whatever the repository must not hold and cannot
# name itself (docs/plan.md, rule 4). Nothing installs it; you copy it, and it stays outside the repository's files:
#   cp tools/pre-push-guard.sh "$(git rev-parse --git-common-dir)/hooks/pre-push"
# (A pre-push hook is already there, lefthook's after pnpm install in cloud/? Call this script from it instead.)
# Your patterns are regular expressions (case is ignored), from your git config or from a file inside .git, which is
# never committed:
#   git config --global --add pisco.private '<pattern>'
#   echo '<pattern>' >> "$(git rev-parse --git-common-dir)/pisco-private"
# tests/run.sh guard reads them too. A refused push says what and why; git push --no-verify skips the hook.
set -uo pipefail
root=$(git rev-parse --show-toplevel) || exit 1
command -v node > /dev/null || { echo "pre-push: no node for tools/guard.mjs (git push --no-verify skips it)"; exit 1; }
remote=${1:-origin}; fail=0
while read -r local_ref local_sha remote_ref remote_sha; do
  [[ $local_sha =~ ^0+$ ]] && continue   # a ref deleted
  # the base: what the remote has of this ref, else where the commit left the remote's main
  if [[ ! $remote_sha =~ ^0+$ ]] && git cat-file -e "$remote_sha^{commit}" 2> /dev/null; then base=$remote_sha
  else base=$(git merge-base "$local_sha" "refs/remotes/$remote/main" 2> /dev/null || true); fi
  echo "pre-push: $local_ref -> $remote_ref"
  node "$root/tools/guard.mjs" --tree "$local_sha" ${base:+--base "$base"} --personal || fail=1
done
exit $fail
