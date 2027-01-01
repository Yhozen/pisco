// SPDX-License-Identifier: GPL-2.0-or-later
// Where a run of an app is, from the click to its end, and how what the player says moves it on.
import { Match, Schema } from "effect";
import { UiSchema } from "effect/ui";
import type { PlayerSays } from "./messages.ts";

export const Phase = UiSchema.TaggedEnum({
  // The frame is there and its page has not said a word.
  Opening: {},
  Loading: { step: Schema.Literals(["fetching", "compiling", "starting"]), bytes: Schema.Number },
  Running: { firstMs: Schema.Number, keyboard: Schema.Literals(["app", "page"]) },
  // Asked to stop or to start again: the player writes what the app saved, then loads its page again.
  Leaving: { to: Schema.Literals(["poster", "again"]) },
  Ended: { code: Schema.Number, ms: Schema.Number, firstMs: Schema.NullOr(Schema.Number) },
  Crashed: { code: Schema.Number, line: Schema.String, report: Schema.String, ms: Schema.Number },
  // "absent": the frame loaded and no player answered from it.
  Unsupported: { what: Schema.Literals(["isolation", "webgpu", "jspi", "start", "absent"]) },
});

export type Phase = typeof Phase.Type;

// The player's states while an app starts, as the three steps a person sees. The others come with a message of
// their own (first-frame, exit, crash, unsupported), which is the one followed.
const steps = {
  idle: null,
  checking: "fetching",
  fetching: "fetching",
  compiling: "compiling",
  starting: "starting",
  running: null,
  ended: null,
  crashed: null,
  unsupported: null,
} as const;

const isLeaving = Phase.is("Leaving");

const isRunning = Phase.is("Running");

const isStarting = Phase.isAnyOf(["Opening", "Loading"]);

// The phase after a message. One that makes no sense where the run is changes nothing: the player is another page,
// and a late word of the run before can still come.
export const hear = (phase: Phase, says: PlayerSays): Phase => {
  if (isLeaving(phase)) {
    return says.type === "ready" && phase.to === "again" ? Phase.Opening() : phase;
  }

  return Match.value(says).pipe(
    Match.discriminatorsExhaustive("type")({
      ready: () => phase,
      state: ({ bytes, state }) => {
        const step = steps[state];

        return step !== null && isStarting(phase) ? Phase.Loading({ step, bytes }) : phase;
      },
      "first-frame": ({ ms }) => (isStarting(phase) ? Phase.Running({ firstMs: ms, keyboard: "page" }) : phase),
      keyboard: ({ captured }) =>
        isRunning(phase) ? Phase.Running({ ...phase, keyboard: captured ? "app" : "page" }) : phase,
      save: () => phase,
      exit: ({ code, ms }) => Phase.Ended({ code, ms, firstMs: isRunning(phase) ? phase.firstMs : null }),
      crash: ({ code, line, ms, report }) => Phase.Crashed({ code, line, ms, report }),
      unsupported: ({ what }) => Phase.Unsupported({ what }),
    }),
  );
};
