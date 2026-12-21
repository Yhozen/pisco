// SPDX-License-Identifier: GPL-2.0-or-later
// node tests/dxbccompare.mjs (tests/dxbcdiff.sh): what the differential check takes for equal (diff-page.mjs compare)
import { compare } from '../tools/dxbc-wgsl/diff-page.mjs'; import { EVENTS } from '../tools/dxbc-wgsl/dxbc-ref.mjs';
import { leave } from '../web/leave.mjs';

const DENORMAL = +Object.keys(EVENTS).find((k) => EVENTS[k] === 'denormal'), NAN = +Object.keys(EVENTS).find((k) => EVENTS[k] === 'nan'), one = 0x3f800000, cases = [
  // [what, the GPU's word, the reference's, its error bound, its events, an f32 output, the answer]
  ['two small integers', 6, 1, 0, 0, false, 'bad'], ['two small negative integers', 0xffffffff, 0xfffffffe, 0, 0, false, 'bad'],
  ['the same integer', 6, 6, 0, 0, false, 'ok'], ['an integer that became 0', 0, 5, 0, 0, false, 'bad'],
  ['a denormal that became 0 in an f32 output', 0, 5, 0, 0, true, 'ok'], ['a denormal that became another there', 6, 5, 0, 0, true, 'bad'],
  ["a zero's sign", 0x80000000, 0, 0, 0, false, 'ok'], ['a denormal a float operation met', 0, 5, 0, DENORMAL, false, 'ok'],
  ["a NaN's sign, that a float operation met", 0x7fffffff, 0xffffffff, 0, NAN, false, 'ok'], ['a NaN moved, not the same', 0x7fffffff, 0xffffffff, 0, 0, false, 'bad'],
  ['a float within its bound', one + 1, one, 2 ** -23, 0, false, 'ok'], ['a float the reference has no bound for', one + 1, one, 0, 0, false, 'bad'],
];
let bad = 0;
for (const [what, gpu, ref, err, events, f32, want] of cases) { const got = compare(gpu, ref, err, events, f32); if (got !== want) { bad++; console.log(`${what}: ${got}, not ${want}`); } }
console.log(`dxbccompare: ${cases.length - bad} of ${cases.length} cases as expected`);
leave(bad ? 1 : 0);
