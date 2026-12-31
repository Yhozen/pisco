// SPDX-License-Identifier: GPL-2.0-or-later
// WGSL as wgpu 31 needs it, for the native host (native.mjs): changes that no other host needs.
//
// keepForContinuing: what a loop's body works out may be named in its `continuing` part. naga's HLSL (and its Metal, written
// the same way) puts that part at the start of the next round and works the value out again there, after the counters
// it came from have changed: `n = i + 1; i = n; break if n == 4` ended a round early. So each `let` of the body that
// `continuing` names is kept in a variable, and named there by that. naga's SPIR-V has it right: Vulkan needs none of it.
const closes = (s, at) => { let n = 0; for (let k = at; k < s.length; k++) { if (s[k] === '{') n++; else if (s[k] === '}' && !--n) return k; } return -1; };
export function keepForContinuing(code) {
  const edits = []; let made = 0;
  for (const m of code.matchAll(/\bcontinuing\s*\{/g)) {
    const open = m.index + m[0].length - 1, end = closes(code, open); if (end < 0) continue;
    let from = m.index, n = 0; while (--from >= 0) { if (code[from] === '}') n++; else if (code[from] === '{' && n-- === 0) break; }   // (the loop's own brace)
    const named = new Set(code.slice(open, end).match(/\b[A-Za-z_]\w*\b/g)), kept = new Map(); let depth = 0;
    for (const t of code.slice(from + 1, m.index).matchAll(/[{}]|\blet\s+(\w+)[^;{}]*;/g)) {
      if (t[0] === '{') depth++; else if (t[0] === '}') depth--;
      else if (!depth && named.has(t[1]) && !/=\s*\(*&/.test(t[0])) {   // (a pointer cannot be kept: naga writes none)
         const v = `pisco_kept_${made++}`; kept.set(t[1], v); edits.push([from + 1 + t.index + t[0].length, 0, ` var ${v} = ${t[1]};`]); }
    }
    if (kept.size) for (const t of code.slice(open, end).matchAll(/(?<![.\w])[A-Za-z_]\w*\b/g)) if (kept.has(t[0])) edits.push([open + t.index, t[0].length, kept.get(t[0])]);
  }
  for (const [at, n, s] of edits.sort((a, b) => b[0] - a[0])) code = code.slice(0, at) + s + code.slice(at + n);
  return code;
}
