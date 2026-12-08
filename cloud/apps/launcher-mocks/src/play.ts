// SPDX-License-Identifier: GPL-2.0-or-later
// The one-click chain, pretended: the launcher's states (cloud/apps/launcher/src/play/chain.ts) with a clock in place
// of PISCO. A build that took minutes plays in about six seconds; what it shows is what the real one says.
import { Schema, Stream } from "effect";
import { Subscription, UiSchema } from "effect/ui";
import { byName } from "./games.ts";

export const Sim = UiSchema.TaggedEnum({
  Idle: {},
  // It downloads from its maker, or needs the person's file: they say yes first.
  Consent: { name: Schema.String },
  Building: { name: Schema.String, progress: Schema.Number },
  // From the click to the first picture
  Starting: { name: Schema.String, ticks: Schema.Number },
  Running: { name: Schema.String },
});

export type Sim = typeof Sim.Type;

export const Show = Schema.Literals(["consent", "building", "running", "detail", "menu"]);

export type Show = typeof Show.Type;

// The state a mock opens in, from its address: `?game=tag&show=building&p=0.6` (for screenshots).
export const simFrom = (game: string | undefined, show: Show | undefined, p: string | undefined): Sim => {
  if (game === undefined) {
    return Sim.Idle();
  }

  if (show === "consent") {
    return Sim.Consent({ name: game });
  }

  if (show === "building") {
    return Sim.Building({ name: game, progress: Number(p ?? "0.55") });
  }

  if (show === "running") {
    return Sim.Running({ name: game });
  }

  return Sim.Idle();
};

// Play pressed on a game
export const press = (name: string): Sim => {
  const g = byName(name);

  if (g.state === "installed") {
    return Sim.Starting({ name, ticks: 0 });
  }

  if (g.state === "steam") {
    return Sim.Building({ name, progress: 0 });
  }

  return Sim.Consent({ name });
};

export const yes = (sim: Sim): Sim => (Sim.is("Consent")(sim) ? Sim.Building({ name: sim.name, progress: 0 }) : sim);

const TICK_MS = 50;
const BUILD_TICKS = 120;
const START_TICKS = 16;

export const tick = (sim: Sim): Sim => {
  if (Sim.is("Building")(sim)) {
    const progress = sim.progress + 1 / BUILD_TICKS;

    return progress >= 1 ? Sim.Starting({ name: sim.name, ticks: 0 }) : Sim.Building({ name: sim.name, progress });
  }

  if (Sim.is("Starting")(sim)) {
    return sim.ticks + 1 >= START_TICKS
      ? Sim.Running({ name: sim.name })
      : Sim.Starting({ name: sim.name, ticks: sim.ticks + 1 });
  }

  return sim;
};

// The clock, while something moves and the address did not freeze it
export const clock = <M>(sim: Sim, frozen: boolean, message: M) =>
  !frozen && (Sim.is("Building")(sim) || Sim.is("Starting")(sim))
    ? [Subscription.make("clock", Stream.tick(`${TICK_MS} millis`).pipe(Stream.map(() => message)))]
    : [];

export const nameOf = (sim: Sim): string | null => (Sim.is("Idle")(sim) ? null : sim.name);
