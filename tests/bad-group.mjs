#!/usr/bin/env node
// SPDX-License-Identifier: GPL-2.0-or-later
// tests/bad-group.mjs: bind groups WebGPU refuses (web/gpu/group-check.js), on a stand-in for its device: the refused
// one is named once (after the first error; before it no scope is opened), with the text of its slots; the draws that ask for it are told, those of the others are not; the
// error scopes are in pairs; a device that throws or is lost leaves nothing open.
import { groupCheck } from '../web/gpu/group-check.js';
import { leave } from '../web/leave.mjs';
let checks = 0, bad = 0; const is = (what, got, want) => { checks++; if (JSON.stringify(got) !== JSON.stringify(want)) { bad++; console.log(`FAIL ${what}: ${JSON.stringify(got)}, not ${JSON.stringify(want)}`); } };
const log = []; let open = 0, asked = 0;
const device = {
  pushErrorScope(kind) { is('the scope', kind, 'validation'); open++; },
  popErrorScope() { open--; const last = device.last; return device.lost ? Promise.reject(new Error('lost')) : Promise.resolve(last?.wrong ? { message: 'dimension e2D is not Cube\n - more' } : null); },
  createBindGroup(d) { if (d.throws) { device.last = null; throw new Error('no such layout'); } return device.last = { wrong: d.wrong }; },
};
const c = groupCheck({ device, log: (t) => log.push(t) }), who = (t) => () => { asked++; return t; };
const early = c.make({ wrong: true }, who('early')); is('off until an error', [open, c.has([0, early])], [0, false]); c.on = true;
const good = c.make({}, who('good')), wrong = c.make({ wrong: true }, who('shaders a b, t4')), again = c.make({ wrong: true }, who('shaders a b, t4'));
is('nothing is known yet', [c.any, open], [false, 0]);
await new Promise((r) => setTimeout(r));
is('known after the answer', [c.any, c.refused], [true, 2]);
is('only a refused group is named, once', [asked, log], [2, ['gpu: WebGPU error: a bind group was refused, its draws are left out: shaders a b, t4: dimension e2D is not Cube']]);
is('a draw with it', [c.has([0, good, 1, wrong]), c.has([1, again])], [true, true]);
is('a draw without it', [c.has([0, good, 1, good]), c.has([])], [false, false]);
let threw = ''; try { c.make({ throws: true }, who('x')); } catch (e) { threw = e.message; }
is('a throw is passed on, its scope closed', [threw, open], ['no such layout', 0]);
device.lost = true; c.make({}, who('x')); await new Promise((r) => setTimeout(r));
is('a lost device', [open, c.refused, log.length], [0, 2, 1]);
console.log(`${bad ? 'FAIL' : 'PASS'} bad-group: ${checks - bad} of ${checks} checks`); leave(bad ? 1 : 0);
