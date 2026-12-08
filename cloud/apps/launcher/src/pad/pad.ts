// SPDX-License-Identifier: GPL-2.0-or-later
// A gamepad, as the launcher reads it: the d-pad or the left stick moves the focus, A presses what has it, B goes back.
// A pure function of two snapshots, so it is tested without a pad. The buttons are the W3C's standard mapping
// (https://w3c.github.io/gamepad/#remapping): 0 A, 1 B, 3 Y, 9 Start (the menu), 12 up, 13 down, 14 left, 15 right;
// axes 0 and 1 the left stick.
import { Schema } from "effect";

export const PadSnapshot = Schema.Struct({
  buttons: Schema.Array(Schema.Boolean),
  axes: Schema.Array(Schema.Number),
});

export type PadSnapshot = typeof PadSnapshot.Type;

export const PadAction = Schema.Literals(["up", "down", "left", "right", "press", "back", "details", "menu"]);

export type PadAction = typeof PadAction.Type;

export const released: PadSnapshot = { buttons: [], axes: [] };

// A stick counts as pushed past this, and as let go under the lower one: a stick resting near the line does not
// flicker.
const PUSHED = 0.6;
const LET_GO = 0.35;

export const Direction = Schema.Literals(["up", "down", "left", "right"]);

export type Direction = typeof Direction.Type;

const buttons: ReadonlyArray<readonly [number, PadAction]> = [
  [12, "up"],
  [13, "down"],
  [14, "left"],
  [15, "right"],
  [0, "press"],
  [1, "back"],
  [3, "details"],
  [9, "menu"],
];

const sticks: ReadonlyArray<readonly [Direction, number, 1 | -1]> = [
  ["up", 1, -1],
  ["down", 1, 1],
  ["left", 0, -1],
  ["right", 0, 1],
];

const pushed = (pad: PadSnapshot, axis: number, sign: 1 | -1, line: number) => (pad.axes[axis] ?? 0) * sign > line;

// What happened between two snapshots: a button that went down, a stick that went past the line. Held, nothing more.
export const padActions = (before: PadSnapshot, now: PadSnapshot): ReadonlyArray<PadAction> => {
  const pressed = buttons.flatMap(([i, action]) =>
    now.buttons[i] === true && before.buttons[i] !== true ? [action] : [],
  );

  const moved = sticks.flatMap(([direction, axis, sign]) =>
    pushed(now, axis, sign, PUSHED) && !pushed(before, axis, sign, LET_GO) ? [direction] : [],
  );

  return [...new Set([...pressed, ...moved])];
};
