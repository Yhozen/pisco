// SPDX-License-Identifier: GPL-2.0-or-later
// Bind groups WebGPU refuses. An invalid group makes the whole list of commands it is set in invalid, and all of the
// list's draws are lost, without a word on which one was at fault. Each new group is made inside an error scope of its
// own: when the answer comes (a moment later: the list that used the group first is lost all the same), the group is
// named once, with its shaders and what each of their slots held, and from then on the draws that ask for it are left
// out alone and counted (`gpu skipped: a bind group WebGPU refused`).
// Cost: a new group, two calls and one answer. A group made before: nothing. A draw: one look at `any`.
export function groupCheck({ device, log }) {
  const bad = new WeakSet(), said = new Set();
  const check = {
    any: false,   // whether WebGPU has refused a group so far
    refused: 0,
    // the group of `desc`; `who()`: its shaders and slots as text, asked for only when it is refused
    make(desc, who) {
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
