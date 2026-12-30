# Notes for agents

Start with [docs/plan.md](docs/plan.md) (the parts and the rules a change follows) and [docs/status.md](docs/status.md).
Text about finished work is folded out of the docs: before digging through git history for how something was done
or why, search [docs/folded.md](docs/folded.md) (`grep -n -i <word> docs/folded.md`); each record names the commit
with the full text.

Touching a recipe, a base, an image's config or layers, a session, a host function, an `SW_*` variable, or how apps
are installed and published? The contract is [docs/spec/](docs/spec/README.md): read its README, then only the page
it points you to. Change the spec in the same pull request (rule 7); `tests/run.sh spec` checks the lists match the
code.

Working in `cloud/` (the site on Cloudflare, a pnpm workspace of its own)? Read [cloud/AGENTS.md](cloud/AGENTS.md).

The repository is public. Nothing of an app (a game's files, lifted output, shader dumps, screenshots) and nothing
private (a home folder, an address) goes into a commit, even one a later commit undoes: `tests/run.sh guard` checks
the tree and every commit of the branch (rule 4). A new binary or a file over 1 MiB needs a line in `guard.toml`, with
its reason. Patterns of your own (a name, a folder) go in `git config pisco.private`; `tools/pre-push-guard.sh` is a
hook that checks them before a push.

Write in the project's plain style: short sentences, what was measured, no marketing.

## Commands

```sh
tools/setup-toolchain.sh wasi                         # wasi-sdk into ~/tools (also: mingw musl naga stella)
cargo build --release -p pisco -p pisco-lifter
BASE=<base> tools/build-app.sh <exe> out/<app>        # lift + compile -> out/<app>/app.wasm
SW_CLOCK=16667 node web/run-node.mjs out/<app>/app.wasm <exe> [args]
node tools/run-chrome.mjs out/<app>/app.wasm <exe>    # headless Chrome, WebGPU
target/release/pisco build recipes/<app> --input <id>=<path>   # an input by its id in the recipe
target/release/pisco run out/images/<app>
node tools/web-export.mjs <out> <image>...          # an image as plain files for a web server: <out>/play/<v>/?app=<app>
tests/run.sh [step ...]                               # default steps need no game files; see the header of tests/run.sh
tests/run.sh layout spec                              # quick checks for base/spec changes
tests/run.sh guard                                    # nothing of an app or private: the tree, the commits
```

## Troubleshooting

- **Hitting a browser performance wall?** Profile first (a Chrome Performance trace of the app's worker;
  `TRACE=<file> node tools/run-chrome.mjs ...` records one and `node tools/trace-top.mjs <file>` sums it): the case
  in [docs/hosts.md](docs/hosts.md) looked like the browser and was ours. If it really is the browser (WebGPU's
  features, memory, the GPU process), that page has the alternatives weighed. The drawing half of the one it proposes
  runs: the native host, wgpu under Node ([docs/native-host.md](docs/native-host.md)).
