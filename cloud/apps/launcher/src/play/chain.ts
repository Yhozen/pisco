// SPDX-License-Identifier: GPL-2.0-or-later
// The one-click chain: from Play to the game running, through whatever it takes first (a yes to download from its
// maker, an install), as one state. Each state is one member; a page holds one.
import { Schema } from "effect";
import { UiSchema } from "effect/ui";
import { BuildSteps, expect } from "@pisco-cloud/local/BuildSteps";
import type { Game } from "../shelf/shelf.ts";
import { fromMakers, missing } from "../shelf/shelf.ts";

export const Play = UiSchema.TaggedEnum({
  Idle: {},
  // It will download something, from its maker or another one: the person says yes or no first.
  Consent: {},
  // Its file is the person's, and PISCO cannot find it: where to get it, and the command that builds it from it.
  NeedsFile: {},
  // `stopping`: Cancel was pressed, and the install has not said it stopped yet.
  Installing: { build: BuildSteps, fetch: Schema.Boolean, stopping: Schema.Boolean },
  // The player, from the click to its first picture. `run` keys it: a new run is a new player.
  Starting: { play: Schema.String, run: Schema.Number },
  Running: { play: Schema.String, run: Schema.Number, firstMs: Schema.Number },
  // It is in a window of its own, on PISCO's native host: from the click until PISCO says that it ended.
  Window: {},
  Ended: { play: Schema.String, run: Schema.Number, code: Schema.Number, ms: Schema.Number },
  Failed: { message: Schema.String },
});

export type Play = typeof Play.Type;

// The steps a build from files is expected to take; one that does not come is dropped as a later one begins.
const building = ["compiler", "fetch", "check", "unpack", "read", "compile", "system", "pack"];

// What Play does with a game, as it stands.
export const FirstStep = UiSchema.TaggedEnum({
  Start: { play: Schema.String },
  Open: {},
  Ask: {},
  Install: { fetch: Schema.Boolean, build: BuildSteps },
  Tell: { play: Play },
});

export type FirstStep = typeof FirstStep.Type;

export const firstStep = (game: Game): FirstStep => {
  if (game.installed !== null && game.installed.window) {
    return FirstStep.Open();
  }

  if (game.installed !== null && game.installed.play !== null) {
    return FirstStep.Start({ play: game.installed.play });
  }

  // The page says how to get it; there is nothing to start.
  if (game.elsewhere === true) {
    return FirstStep.Tell({ play: Play.Idle() });
  }

  const steps: Record<Game["app"]["needs"], () => FirstStep> = {
    pull: () => FirstStep.Install({ fetch: false, build: expect([]) }),
    publisher: () => FirstStep.Ask(),
    yours: () =>
      missing(game).length > 0
        ? FirstStep.Tell({ play: Play.NeedsFile() })
        : fromMakers(game).length > 0
          ? FirstStep.Ask()
          : FirstStep.Install({ fetch: false, build: expect(building.filter((id) => id !== "fetch")) }),
    checkout: () =>
      FirstStep.Tell({
        play: Play.Failed({ message: `${game.app.title} is built only from PISCO’s source for now.` }),
      }),
  };

  return steps[game.app.needs]();
};

export const afterYes = (): BuildSteps => expect(building);

// The states in which the player is on the page.
export const isPlaying = Play.isAnyOf(["Starting", "Running"]);

// The states in which the pad is the game's: it has this window, or one of its own.
export const hasPad = Play.isAnyOf(["Starting", "Running", "Window"]);
