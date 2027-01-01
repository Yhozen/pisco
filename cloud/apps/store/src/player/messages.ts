// SPDX-License-Identifier: GPL-2.0-or-later
// What the player says to the page around it, and takes from it: version 1 of docs/player.md, the parts the store
// uses. A message of another version, or of a type not here (`size`, `sound`), is not decoded and is dropped.
import { Schema } from "effect";

const says = <const Type extends string, const Fields extends Schema.Struct.Fields>(type: Type, fields: Fields) =>
  Schema.Struct({ player: Schema.Literal(1), type: Schema.Literal(type), ...fields });

export const PlayerSays = Schema.Union([
  says("ready", {}),
  says("state", {
    state: Schema.Literals([
      "idle",
      "checking",
      "fetching",
      "compiling",
      "starting",
      "running",
      "ended",
      "crashed",
      "unsupported",
    ]),
    bytes: Schema.Number,
  }),
  says("first-frame", { ms: Schema.Number }),
  says("keyboard", { captured: Schema.Boolean, why: Schema.optionalKey(Schema.Literals(["esc", "page"])) }),
  says("save", { name: Schema.String }),
  says("exit", { code: Schema.Number, ms: Schema.Number }),
  says("crash", { code: Schema.Number, line: Schema.String, report: Schema.String, ms: Schema.Number }),
  says("unsupported", { what: Schema.Literals(["isolation", "webgpu", "jspi", "start"]) }),
]);

export type PlayerSays = typeof PlayerSays.Type;

export const decodePlayerSays = Schema.decodeUnknownOption(PlayerSays);

export const PlayerTakes = Schema.Union([
  Schema.Struct({ type: Schema.Literal("stop") }),
  Schema.Struct({ type: Schema.Literal("restart"), args: Schema.optional(Schema.String) }),
]);
