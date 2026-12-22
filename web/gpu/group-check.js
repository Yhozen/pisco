// SPDX-License-Identifier: GPL-2.0-or-later
// Bind groups WebGPU refuses. An invalid group makes the whole list of commands it is set in invalid, and all of the
// list's draws are lost, without a word on which one was at fault. After the device's first error the back end makes its
// groups again (`on`), each inside an error scope of its own. When the answer comes, a refused group is named once, with
// its shaders and what each of their slots held, and from then on the draws that ask for it are left out alone and
// counted (`gpu skipped: a bind group WebGPU refused`). The lists sent until then are lost, and later the first one with
// a new refused group: WebGPU answers only after a list was sent.
// Cost: none until an error comes, but a look at `any` a draw. Then a new group is two calls and one answer more.
export function groupCheck({ device, log }) {
  const bad = new WeakSet(), said = new Set();
  const check = {
    on: false,    // whether each new group is checked
    any: false,   // whether WebGPU has refused a group so far
    refused: 0,
    // the group of `desc`; `who()`: its shaders and slots as text, asked for only when it is refused
    make(desc, who) {
      if (!check.on) return device.createBindGroup(desc);
      device.pushErrorScope('validation');
      let group; try { group = device.createBindGroup(desc); } finally {
        const answer = device.popErrorScope();
        answer.then((e) => {
          if (!e) return;
          if (group) bad.add(group);
          check.any = true; check.refused++;
          const text = who(); if (said.has(text) || said.size >= 50) return;
          said.add(text); log(`gpu: WebGPU error: a bind group was refused, its draws are left out: ${text}: ${e.message.split('\n')[0]}`);
        }, () => {});   // (the device is lost: said elsewhere)
      }
      return group;
    },
    // whether one of a draw's groups (numbers and groups by turns: bindGroups) was refused
    has(groups) { for (let j = 1; j < groups.length; j += 2) if (bad.has(groups[j])) return true; return false; },
  };
  return check;
}
