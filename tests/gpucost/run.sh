#!/bin/bash
# SPDX-License-Identifier: GPL-2.0-or-later
# tests/gpucost/run.sh: what WebGPU's calls cost through a browser and with Dawn in the caller's process
# (docs/research/gpu-paths.md). The same draws, bind groups, passes and buffer writes (bench-core.mjs), nothing
# rasterised, run:
#   chrome          a page in headless Chrome: the page's thread, Dawn's wire, the GPU process
#   chrome, novalid the same with --enable-dawn-features=skip_validation
#   dawn.node       Node on Dawn's node bindings (npm's webgpu, fetched into out/gpucost/dawn): Dawn in this process
#   dawn.node null  the same on Dawn's null back end: the bindings and Dawn's front end alone
# "call" is the calling thread's time to the end of queue.submit, "done" the time to onSubmittedWorkDone, both in
# microseconds a unit (a draw, a pass, a write), the least of RUNS runs' medians.
# GPU=host uses the machine's own GPU (a Mac: Metal, and dawn.node's backend=metal); without it both use
# SwiftShader, whose own cost a draw (about 15 to 25 us here) hides Dawn's in "done".
# Run from the repository root. Environment: RUNS (default 3), N (draws a frame, default 4000), L (full-screen
# triangles a frame, default 40), FRAMES (frames a case, default 14), CHROME.
set -euo pipefail
here=tests/gpucost; out=out/gpucost; RUNS=${RUNS:-3}; mkdir -p "$out"
if [ ! -d "$out/dawn/node_modules/webgpu" ]; then mkdir -p "$out/dawn"; (cd "$out/dawn" && npm init -y > /dev/null && npm install --ignore-scripts webgpu > /dev/null); fi
if [ "${GPU:-}" = host ]; then backend=$([ "$(uname)" = Darwin ] && echo metal || echo vulkan)
else backend=vulkan; chrome_dir=$(dirname "$(readlink -f "$(command -v "${CHROME:-google-chrome}")")")
  export VK_ICD_FILENAMES="$chrome_dir/vk_swiftshader_icd.json" LD_LIBRARY_PATH="$chrome_dir${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; fi
for i in $(seq "$RUNS"); do   # (a side that fails leaves its reason in its .err file, which the table names)
  node "$here/chrome.mjs" > "$out/chrome.$i.json" 2> "$out/chrome.$i.err" || true
  node "$here/chrome.mjs" --enable-dawn-features=skip_validation > "$out/chrome-novalid.$i.json" 2> "$out/chrome-novalid.$i.err" || true
  node "$here/node.mjs" "$out/dawn" "backend=$backend" > "$out/dawn.$i.json" 2> "$out/dawn.$i.err" || true
  node "$here/node.mjs" "$out/dawn" backend=null > "$out/dawn-null.$i.json" 2> "$out/dawn-null.$i.err" || true
done
node - "$out" "$RUNS" <<'JS'
const fs = require('fs'), [dir, runs] = process.argv.slice(2);
const sides = [['chrome', 'chrome'], ['chrome, novalid', 'chrome-novalid'], ['dawn.node', 'dawn'], ['dawn.node null', 'dawn-null']];
const best = {}, names = [], info = {}; let adapters = {};
for (const [label, file] of sides) for (let i = 1; i <= +runs; i++) {
  let r; try { r = JSON.parse(fs.readFileSync(`${dir}/${file}.${i}.json`, 'utf8').trim().split('\n').pop()); }
  catch { r = { error: 'no result: ' + fs.readFileSync(`${dir}/${file}.${i}.err`, 'utf8').trim().split('\n').slice(-3).join(' | ') }; }
  if (r.error) { console.log(`${label}, run ${i}: ${r.error}`); continue; }
  adapters[label] = r.adapter; if (!info[label]) info[label] = r;
  for (const c of r.cases) { if (!names.includes(c.name)) names.push(c.name);
    const k = label + '|' + c.name, v = [c.call_ms * 1000 / c.units, c.done_ms * 1000 / c.units];
    best[k] = best[k] ? [Math.min(best[k][0], v[0]), Math.min(best[k][1], v[1])] : v; }
}
for (const [label] of sides) console.log(`${label}: ${adapters[label] ?? 'no result'}`);
for (const label of ['chrome', 'dawn.node']) if (info[label]?.features) console.log(`${label}: ${info[label].features.length} features: ${info[label].features.join(' ')}\n${label}: limits ${JSON.stringify(info[label].limits)}`);
const f = (v) => (v >= 100 ? v.toFixed(0) : v >= 10 ? v.toFixed(1) : v.toFixed(2));
console.log('us a unit, call / done'.padEnd(50) + sides.map(([l]) => l.padStart(19)).join(''));
for (const n of names) console.log(n.padEnd(50) + sides.map(([l]) => { const v = best[l + '|' + n]; return (v ? `${f(v[0])} / ${f(v[1])}` : '-').padStart(19); }).join(''));
JS
