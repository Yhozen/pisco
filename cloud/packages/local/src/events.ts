// SPDX-License-Identifier: GPL-2.0-or-later
// What an install says as it goes (docs/spec/local.md#events): `pisco install --json`'s lines, and the server's own
// (`job`, `cancelled`, `wait`) between them. Fields a line has and these do not name are ignored, and so is an event
// of a kind not here: a field or an event may be added in version 1.
import { Option, Schema } from "effect";

// The steps a person sees (docs/spec/local.md, the table of steps). A step of a newer pisco is kept by its own id.
export const StepId = Schema.String;

export type StepId = typeof StepId.Type;

const event = <const Name extends string, const Fields extends Schema.Struct.Fields>(name: Name, fields: Fields) =>
  Schema.Struct({ event: Schema.Literal(name), t: Schema.optionalKey(Schema.Number), ...fields });

export const JobState = Schema.Literals(["queued", "running", "done", "failed", "cancelled"]);

export type JobState = typeof JobState.Type;

export const InstallEvent = Schema.Union([
  event("start", { command: Schema.String, what: Schema.String, pisco: Schema.String }),
  event("step", {
    step: StepId,
    text: Schema.String,
    url: Schema.optionalKey(Schema.NullOr(Schema.String)),
    total: Schema.optionalKey(Schema.NullOr(Schema.Number)),
    program: Schema.optionalKey(Schema.String),
    input: Schema.optionalKey(Schema.String),
  }),
  event("progress", {
    step: StepId,
    done: Schema.optionalKey(Schema.Number),
    of: Schema.optionalKey(Schema.Number),
    bytes: Schema.optionalKey(Schema.Number),
    total: Schema.optionalKey(Schema.NullOr(Schema.Number)),
  }),
  event("step-done", {
    step: StepId,
    seconds: Schema.Number,
    cached: Schema.optionalKey(Schema.Boolean),
    failed: Schema.optionalKey(Schema.Boolean),
  }),
  event("log", { text: Schema.String, stderr: Schema.optionalKey(Schema.Boolean) }),
  event("built", { app: Schema.String, manifest: Schema.String, seconds: Schema.Number }),
  event("done", { app: Schema.String, manifest: Schema.String }),
  event("error", { message: Schema.String }),
  event("job", { id: Schema.String, app: Schema.String, state: JobState }),
  event("cancelled", { id: Schema.String, app: Schema.String, removed: Schema.Array(Schema.String) }),
  event("wait", {}),
]);

export type InstallEvent = typeof InstallEvent.Type;

const decode = Schema.decodeUnknownOption(InstallEvent);

const decodeJson = Schema.decodeUnknownOption(Schema.fromJsonString(Schema.Unknown));

// None for a line that is not an event this page knows.
export const readEvent = decode;

// The lines of an ndjson text, as events; what is not one is left out.
export const readEvents = (text: string): ReadonlyArray<InstallEvent> =>
  text
    .split("\n")
    .filter((line) => line.trim() !== "")
    .flatMap((line) => Option.toArray(Option.flatMap(decodeJson(line), readEvent)));
