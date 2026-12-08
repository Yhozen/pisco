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
```

## Troubleshooting

- **Hitting a browser performance wall?** Profile first (a Chrome Performance trace of the app's worker;
  `TRACE=<file> node tools/run-chrome.mjs ...` records one and `node tools/trace-top.mjs <file>` sums it): the case
  in [docs/hosts.md](docs/hosts.md) looked like the browser and was ours. If it really is the browser (WebGPU's
  features, memory, the GPU process), that page has the alternatives weighed and the proposed fix: a native Rust host
  (wasmtime + wgpu) next to the browser.
