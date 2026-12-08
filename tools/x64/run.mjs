// SPDX-License-Identifier: GPL-2.0-or-later
// run.mjs <sdk dir> <kernel.wasm> [--distro <image.erofs>] [--net] [--nojit] [--mem MiB] [--mount <host dir>:<guest path>]
//   [--profile <file.json> [--profile-root <host copy of the guest's root>]] [--stats] -- <sh command>
// --stats: with a kernel built by the fork's `kernel/build.sh stats`, the emulator's counters at the end: the share
// of instructions run by compiled code, hand-backs by op kind, and the instructions run by the reference executor
// (`generic`) by encoding (our patch counts them).
// One shell command in a guest of unkernel's Node SDK, on a kernel given by its file (docs/research/x86-paths.md:
// the x86-64 kernel of the fork, or upstream's aarch64 one): prints its stdout, then "exit N, T ms" on stderr.
import { pathToFileURL } from "node:url";
import { resolve, sep } from "node:path";
import { existsSync, readFileSync, statSync, writeFileSync } from "node:fs";
const a = process.argv.slice(2), at = a.indexOf("--");
const opt = (n) => { const i = a.indexOf(n); return i >= 0 && i < at ? a[i + 1] : undefined; };
const sdk = await import(pathToFileURL(resolve(a[0], "dist/node.mjs")).href);
const options = { kernel: resolve(a[1]), memoryMiB: Number(opt("--mem") ?? 2048) };
if (opt("--distro")) options.distro = resolve(opt("--distro"));
if (a.slice(0, at).includes("--net")) options.net = sdk.directBackend();
if (a.slice(0, at).includes("--nojit")) options.jit = false;
if (a.slice(0, at).includes("--log")) options.log = (t) => process.stderr.write(`[log] ${t}${String(t).endsWith("\n") ? "" : "\n"}`);   // (the kernel's console)   // (kwemu interprets everything)
if (opt("--mount")) { const [host, guest] = opt("--mount").split(":"); options.mounts = { [guest]: sdk.nodeFs(resolve(host)) }; }
// (--profile: a sample of the guest's user pc every million instructions, by file, offset and command)
if (opt("--profile")) options.profile = { insns: 1000000 };
const t0 = performance.now();
const vm = await sdk.createKernel(options);
const boot = performance.now() - t0;
const t1 = performance.now();
const r = await vm.exec("/bin/sh", ["-c", a.slice(at + 1).join(" ")], { user: "root" });
// (wait for the writes: process.exit drops what a pipe has not taken yet)
const put = (stream, text) => new Promise((done) => stream.write(text, done));
await put(process.stdout, r.stdout);
if (r.stderr) await put(process.stderr, r.stderr);
console.error(`exit ${r.exitCode}${r.signal ? " signal " + r.signal : ""}, boot ${boot.toFixed(0)} ms, command ${(performance.now() - t1).toFixed(0)} ms`);
if (opt("--profile")) {
  const report = await vm.profile();
  const top = opt("--profile-root") && resolve(opt("--profile-root"));
  if (report && top) await sdk.symbolizeProfile(report, (p) => {
    const f = resolve(top, `.${p}`);
    return f.startsWith(top + sep) && existsSync(f) && statSync(f).isFile() ? readFileSync(f) : undefined;
  });
  if (report) { writeFileSync(opt("--profile"), JSON.stringify(report, null, 1) + "\n"); console.error(sdk.formatProfile(report)); }
  else console.error("profile: no report");
}
if (a.slice(0, at).includes("--stats")) {
  const k = vm.stats().kwemu;
  if (!k) console.error("stats: not in this kernel");
  else {
    const w = (i) => Number(k.words[i] ?? 0), nk = 192, ic = Math.max(Number(k.icount), 1);
    console.error(`[kwemu] instret=${k.icount} compiled=${(w(11 + nk) * 100 / ic).toFixed(2)}% handbacks=${w(12 + nk)} generic=${w(10)} blocks=${w(4)} decoded=${w(2)}`);
    // (interpreted ops per handler, ops.H in its order; blocks and their instructions)
    const H = "nop mov_rr mov_ri movzx_rr movsx_rr alu_rr alu_ri test_rr test_ri shift_ri shift_rc imul_rr imul_ri neg_not_r inc_dec_r cmov_rr setcc_r bit_r lea_m load_u load_s store_r alu_rm alu8_r alu8_m cmov_rm push_r pop_r load_v store_v vec_op jcc_exit jcc_side jmp_f call_f ret_op jmp_r call_r generic step_cross trap_ill goto".split(" ");
    const oh = [...Array(nk).keys()].map((i) => [i, w(11 + i)]).filter(([, n]) => n).sort((x, y) => y[1] - x[1]);
    const ot = oh.reduce((t, [, n]) => t + n, 0);
    console.error(`[kwemu-interp] ops ${ot} in ${w(4)} blocks (${(w(5) / Math.max(w(4), 1)).toFixed(1)} instructions a block), lookups_slow ${w(0)}, revalidated ${w(1)}, decoded ${w(2)}, resets ${w(3)}, single_steps ${w(6)}, walks r/w/x ${w(7)}/${w(8)}/${w(9)}`);
    console.error(`[kwemu-interp] ${oh.slice(0, 24).map(([i, n]) => `${H[i] ?? i} ${(100 * n / Math.max(ot, 1)).toFixed(1)}%`).join(", ")}`);
    const hb = [...Array(nk).keys()].map((i) => [i, w(13 + nk + i)]).filter(([, n]) => n).sort((x, y) => y[1] - x[1]).slice(0, 12);
    console.error(`[kwemu-handbacks by op kind] ${hb.map(([i, n]) => `${i}:${n}`).join(" ")}`);
    const g = 11 + nk + 2 + nk + 40 + 64, rows = [];
    for (let i = 0; i < 256; i++) if (w(g + 3 * i)) rows.push([w(g + 3 * i) % 2 ** 32 / 1024, w(g + 3 * i + 1), w(g + 3 * i + 2)]);
    rows.sort((x, y) => y[1] + y[2] - x[1] - x[2]);
    for (const [key, n, nj] of rows.slice(0, 40)) {
      const op = key & 0xff, map = (key >> 8) & 3, pp = (key >> 10) & 3, vex = (key >> 12) & 1, reg = (key >> 13) & 7, mem = (key >> 16) & 1, modrm = (key >> 17) & 1;
      console.error(`[generic] ${String(n + nj).padStart(12)} (jit ${String(nj).padStart(11)})  ${vex ? "vex " : ""}${["", "0f ", "0f38 ", "0f3a "][map]}${op.toString(16).padStart(2, "0")}${modrm ? ` /${reg}${mem ? " mem" : ""}` : ""} pp${pp}`);
    }
  }
}
await vm.stop?.();
process.exit(r.exitCode ?? 1);
