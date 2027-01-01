// SPDX-License-Identifier: GPL-2.0-or-later
// The one-click chain, message by message: each way a game is got, and each way it ends.
import { assert, describe, it } from "@effect/vitest";
import { Effect } from "effect";
import { readFileSync } from "node:fs";
import { Component, Router } from "effect/ui";
import { Story } from "effect/ui/testing";
import type { InstallEvent } from "@pisco-cloud/local/events";
import type { CatalogueApp } from "@pisco-cloud/store/catalogue/app";
import { readEvents } from "@pisco-cloud/local/events";
import { MoveFocus } from "../src/pad/Pads.ts";
import {
  CancelJob,
  FindPlay,
  GamePageMessage,
  GamePageNoDeps,
  InstallGame,
  LookAgain,
  OpenWindow,
} from "../src/pages/GamePage.ts";
import { Play } from "../src/play/chain.ts";
import { abbey, castle, inSteam, paint, shelf, temple, twoWays, windowed } from "./fixture.ts";

// hello32's real install (packages/local/test/fixtures), as the server sends it.
const recorded = readEvents(
  readFileSync(new URL("../../../packages/local/test/fixtures/hello32-install.ndjson", import.meta.url), "utf8"),
);

const job = (state: "queued" | "running" | "done" | "failed" | "cancelled"): InstallEvent => ({
  event: "job",
  id: "maze2-1",
  app: "maze2",
  state,
});

const run = (event: { state: "running" | "ended"; code?: number; line?: string | null }) =>
  GamePageMessage.ReceivedRunEvent({ event: { event: "run", app: "rays", ...event } });

const heard = (event: InstallEvent) => GamePageMessage.ReceivedInstallEvent({ event });

const open = (name: string, then?: "play") =>
  Effect.map(Story.make(GamePageNoDeps, { name, then }), (s) => s.loaded("shelf", [...shelf, twoWays, windowed]));

// A game of two parts, its data in Steam here, and its program there or not.
const inParts = (app: CatalogueApp, engine: "found" | "without") => [
  { app, installed: null, steam: [inSteam(app.name, "data", "found"), inSteam(app.name, "engine", engine)] },
];

const playInParts = (app: CatalogueApp, engine: "found" | "without") =>
  Effect.map(Story.make(GamePageNoDeps, { name: app.name }), (s) =>
    s.loaded("shelf", inParts(app, engine)).send(GamePageMessage.ClickedPlay()),
  );

const tag = (play: Play) =>
  Play.match(play, {
    Idle: () => "Idle",
    Consent: () => "Consent",
    NeedsFile: () => "NeedsFile",
    Installing: () => "Installing",
    Starting: () => "Starting",
    Running: () => "Running",
    Window: () => "Window",
    Ended: () => "Ended",
    Failed: () => "Failed",
  });

describe("the chain", () => {
  it.effect(
    "another way to start it: the player's address names it, Play again is the same way; a refusal says so",
    () =>
      Effect.gen(function* () {
        const s = yield* open("camp");
        s.send(GamePageMessage.ClickedStart({ id: "dx12" }));
        assert.deepStrictEqual(s.model.play, Play.Starting({ play: "/play/0.3.0/?app=camp&start=dx12", run: 1 }));

        s.send(GamePageMessage.StartedPlayer({ firstMs: 5 }))
          .send(GamePageMessage.ExitedPlayer({ code: 0, ms: 9 }))
          .send(GamePageMessage.ClickedPlay());
        assert.deepStrictEqual(s.model.play, Play.Starting({ play: "/play/0.3.0/?app=camp&start=dx12", run: 2 }));

        s.send(GamePageMessage.RefusedPlayer({ what: "start" }));
        assert.strictEqual(tag(s.model.play), "Failed");

        s.send(GamePageMessage.ClickedPlay());
        assert.deepStrictEqual(s.model.play, Play.Starting({ play: "/play/0.3.0/?app=camp", run: 3 }));
      }),
  );

  it.effect(
    "installed: Play starts the player; its first frame is Running, its exit Ended; Play again is a new run",
    () =>
      Effect.gen(function* () {
        const s = yield* open("maze");
        assert.deepStrictEqual(s.subscriptions, ["pad"]);

        s.send(GamePageMessage.ClickedPlay());
        assert.deepStrictEqual(s.model.play, Play.Starting({ play: "/play/0.3.0/?app=maze", run: 1 }));
        // The pad is the game's while it has the window.
        assert.deepStrictEqual(s.subscriptions, []);

        s.send(GamePageMessage.StartedPlayer({ firstMs: 2400 }));
        assert.strictEqual(tag(s.model.play), "Running");

        s.send(GamePageMessage.ExitedPlayer({ code: 0, ms: 9000 }));
        assert.deepStrictEqual(s.model.play, Play.Ended({ play: "/play/0.3.0/?app=maze", run: 1, code: 0, ms: 9000 }));

        s.send(GamePageMessage.ClickedPlay());
        assert.deepStrictEqual(s.model.play, Play.Starting({ play: "/play/0.3.0/?app=maze", run: 2 }));
      }),
  );

  it.effect("on the native host: Play opens its window, and the page is as before once it is closed", () =>
    Effect.gen(function* () {
      const s = yield* open("rays");
      s.send(GamePageMessage.ClickedPlay()).expectExact(OpenWindow.make({ name: "rays" }));
      s.next(OpenWindow, run({ state: "running" }));
      assert.deepStrictEqual(s.model.play, Play.Window());
      // The pad is the game's, and a second Play starts no second window.
      assert.deepStrictEqual(s.subscriptions, []);
      s.send(GamePageMessage.ClickedPlay());
      assert.strictEqual(tag(s.model.play), "Window");

      s.next(OpenWindow, run({ state: "ended", code: 0, line: null }))
        .next(OpenWindow, GamePageMessage.EndedRun())
        .end(OpenWindow);
      assert.deepStrictEqual(s.model.play, Play.Idle());
      assert.deepStrictEqual(s.subscriptions, ["pad"]);

      // One that did not end well says its last line, and Play tries again.
      s.send(GamePageMessage.ClickedPlay()).next(
        OpenWindow,
        run({ state: "ended", code: 1, line: "no window: no GPU" }),
      );
      assert.deepStrictEqual(
        s.model.play,
        Play.Failed({ message: "It stopped unexpectedly (exit 1): no window: no GPU" }),
      );
      s.next(OpenWindow, GamePageMessage.EndedRun()).end(OpenWindow);
      assert.strictEqual(tag(s.model.play), "Failed");

      // PISCO says no (it runs already), or goes away while the game runs.
      s.send(GamePageMessage.ClickedPlay())
        .next(OpenWindow, GamePageMessage.FailedRun({ message: "rays is running already, in a window of its own" }))
        .end(OpenWindow);
      assert.strictEqual(tag(s.model.play), "Failed");
      s.send(GamePageMessage.ClickedPlay()).next(OpenWindow, GamePageMessage.EndedRun()).end(OpenWindow);
      assert.strictEqual(tag(s.model.play), "Failed");
    }),
  );

  it.effect("ready to pull: Play installs at once, the steps follow the events, then it starts", () =>
    Effect.gen(function* () {
      const s = yield* open("maze2");
      s.send(GamePageMessage.ClickedPlay()).expectExact(InstallGame.make({ app: "maze2", fetch: false }));

      for (const event of [job("queued"), job("running"), ...recorded.slice(0, 40)]) {
        s.next(InstallGame, heard(event));
      }

      const now = s.model.play;
      assert.isTrue(Play.is("Installing")(now) && now.build.steps.some((step) => step.state === "now"));

      for (const event of [...recorded.slice(40), job("done")]) {
        s.next(InstallGame, heard(event));
      }

      s.expectHas(FindPlay.make({ name: "maze2" }))
        .resolve(FindPlay, GamePageMessage.SucceededFindPlay({ play: "/play/0.3.0/?app=maze2", window: false }))
        // The stream ends after the job's last event: that changes nothing.
        .next(InstallGame, GamePageMessage.EndedInstall())
        .end(InstallGame);

      assert.deepStrictEqual(s.model.play, Play.Starting({ play: "/play/0.3.0/?app=maze2", run: 1 }));
    }),
  );

  it.effect("from its maker: it asks first; No goes back, Yes installs with the person's yes", () =>
    Effect.gen(function* () {
      const s = yield* open("paint");
      s.send(GamePageMessage.ClickedPlay());
      assert.strictEqual(tag(s.model.play), "Consent");
      assert.deepStrictEqual(s.pending, []);

      s.send(GamePageMessage.ClickedNo());
      assert.strictEqual(tag(s.model.play), "Idle");

      s.send(GamePageMessage.ClickedPlay())
        .send(GamePageMessage.ClickedYes())
        .expectExact(InstallGame.make({ app: "paint", fetch: true }))
        .end(InstallGame);
      assert.strictEqual(tag(s.model.play), "Installing");
    }),
  );

  it.effect("your file: found in Steam it installs; not found, it says which file and how to get it", () =>
    Effect.gen(function* () {
      const steam = yield* open("castle");
      steam
        .send(GamePageMessage.ClickedPlay())
        .expectExact(InstallGame.make({ app: "castle", fetch: false }))
        .end(InstallGame);

      const yours = yield* open("pyramid");
      yours.send(GamePageMessage.ClickedPlay());
      assert.strictEqual(tag(yours.model.play), "NeedsFile");
      assert.deepStrictEqual(yours.pending, []);
    }),
  );

  it.effect("two parts in Steam: both there, it installs; one of them missing, nothing is started", () =>
    Effect.gen(function* () {
      const both = yield* playInParts(temple, "found");
      both.expectExact(InstallGame.make({ app: "temple", fetch: false })).end(InstallGame);

      const half = yield* playInParts(temple, "without");
      assert.strictEqual(tag(half.model.play), "NeedsFile");
      assert.deepStrictEqual(half.pending, []);
    }),
  );

  it.effect("the missing part arrives in Steam: Back looks again, and the page has nothing more to ask", () =>
    Effect.gen(function* () {
      const back = yield* playInParts(temple, "without");
      back.send(GamePageMessage.ClickedDone()).expectExact(LookAgain).resolve(LookAgain, Component.noop);
      assert.strictEqual(tag(back.model.play), "Idle");

      // Read again while the page still says what is missing: the same, then all of it.
      const open = yield* playInParts(temple, "without");
      open.loaded("shelf", inParts(temple, "without"));
      assert.strictEqual(tag(open.model.play), "NeedsFile");
      open.loaded("shelf", inParts(temple, "found"));
      assert.strictEqual(tag(open.model.play), "Idle");
      assert.deepStrictEqual(open.pending, []);
    }),
  );

  it.effect("in Steam, with a file from its maker to download: it asks first, and Yes goes with the install", () =>
    Effect.gen(function* () {
      const s = yield* playInParts(abbey, "found");
      assert.strictEqual(tag(s.model.play), "Consent");
      assert.deepStrictEqual(s.pending, []);

      s.send(GamePageMessage.ClickedYes())
        .expectExact(InstallGame.make({ app: "abbey", fetch: true }))
        .end(InstallGame);

      // What is missing in Steam comes before the question.
      const half = yield* playInParts(abbey, "without");
      assert.strictEqual(tag(half.model.play), "NeedsFile");
    }),
  );

  it.effect("built only from source: Play says so", () =>
    Effect.gen(function* () {
      const s = yield* open("kernel");
      s.send(GamePageMessage.ClickedPlay());
      assert.deepStrictEqual(
        s.model.play,
        Play.Failed({ message: "Kernel is built only from PISCO’s source for now." }),
      );
    }),
  );

  it.effect("Cancel asks the job to stop; its events say it stopped, and nothing is installed", () =>
    Effect.gen(function* () {
      const s = yield* open("maze2");
      s.send(GamePageMessage.ClickedPlay())
        .next(InstallGame, heard(job("queued")))
        .next(InstallGame, heard(job("running")));
      s.send(GamePageMessage.ClickedCancel())
        .expectHas(CancelJob.make({ job: "maze2-1" }))
        .resolve(CancelJob, Component.noop);

      const stopping = s.model.play;
      assert.isTrue(Play.is("Installing")(stopping) && stopping.stopping);

      // A second press sends nothing more.
      s.send(GamePageMessage.ClickedCancel()).expectExact(InstallGame);

      s.next(InstallGame, heard({ event: "cancelled", id: "maze2-1", app: "maze2", removed: [] }))
        .next(InstallGame, heard(job("cancelled")))
        .next(InstallGame, GamePageMessage.EndedInstall())
        .end(InstallGame);

      assert.strictEqual(tag(s.model.play), "Idle");
      assert.strictEqual(s.model.notice, "Stopped. What was done is kept; nothing of it was installed.");
    }),
  );

  it.effect("an install that fails says what went wrong; Try again starts over", () =>
    Effect.gen(function* () {
      const s = yield* open("maze2");
      s.send(GamePageMessage.ClickedPlay())
        .next(InstallGame, heard(job("running")))
        .next(InstallGame, heard({ event: "error", message: "no space left on the disk" }))
        .next(InstallGame, heard(job("failed")))
        .end(InstallGame);

      assert.deepStrictEqual(s.model.play, Play.Failed({ message: "no space left on the disk" }));

      s.send(GamePageMessage.ClickedPlay()).expectExact(InstallGame).end(InstallGame);
      assert.strictEqual(tag(s.model.play), "Installing");
    }),
  );

  it.effect("PISCO stops answering midway: it fails, it does not hang", () =>
    Effect.gen(function* () {
      const s = yield* open("maze2");
      s.send(GamePageMessage.ClickedPlay())
        .next(InstallGame, heard(job("running")))
        .next(InstallGame, GamePageMessage.EndedInstall())
        .end(InstallGame);

      assert.deepStrictEqual(
        s.model.play,
        Play.Failed({ message: "The connection to PISCO ended before the install did." }),
      );
    }),
  );

  it.effect("a crash or a window that cannot run it is a failure, with its words", () =>
    Effect.gen(function* () {
      const s = yield* open("maze");
      s.send(GamePageMessage.ClickedPlay()).send(GamePageMessage.CrashedPlayer({ code: 134, line: "unreachable" }));
      assert.deepStrictEqual(s.model.play, Play.Failed({ message: "It stopped unexpectedly (exit 134): unreachable" }));

      s.send(GamePageMessage.ClickedPlay()).send(GamePageMessage.RefusedPlayer({ what: "webgpu" }));
      assert.deepStrictEqual(s.model.play, Play.Failed({ message: "This window cannot draw it: it has no WebGPU." }));
    }),
  );

  it.effect("stopped from the player's bar: back to the game's page", () =>
    Effect.gen(function* () {
      const s = yield* open("maze");
      s.send(GamePageMessage.ClickedPlay())
        .send(GamePageMessage.StartedPlayer({ firstMs: 1 }))
        .send(GamePageMessage.StoppedPlayer());
      assert.strictEqual(tag(s.model.play), "Idle");
    }),
  );

  it.effect("then=play starts it once the game is known, and leaves the address", () =>
    Effect.gen(function* () {
      const s = yield* open("maze", "play");
      assert.strictEqual(tag(s.model.play), "Starting");
      s.expectHas(Router.Replace).resolve(Router.Replace, "navigated");

      // Read again (the shelf is read on each showing): it does not start twice.
      s.send(GamePageMessage.ExitedPlayer({ code: 0, ms: 5 })).loaded("shelf", shelf);
      assert.strictEqual(tag(s.model.play), "Ended");
    }),
  );

  it.effect("a PISCO that builds nothing: Play, or a link that asks to play, installs nothing", () =>
    Effect.gen(function* () {
      for (const app of [paint, castle]) {
        const s = yield* Story.make(GamePageNoDeps, { name: app.name });
        s.loaded("shelf", [{ app, installed: null, steam: [inSteam("castle", "rom", "found")], elsewhere: true }]);
        s.send(GamePageMessage.ClickedPlay());
        assert.strictEqual(tag(s.model.play), "Idle");
        assert.deepStrictEqual(s.pending, []);
      }
    }),
  );

  it.effect("the pad: B leaves the question, then the page; the d-pad moves the focus", () =>
    Effect.gen(function* () {
      const s = yield* open("paint");
      s.send(GamePageMessage.ClickedPlay()).send(GamePageMessage.PressedPad({ action: "back" }));
      assert.strictEqual(tag(s.model.play), "Idle");
      assert.deepStrictEqual(s.pending, []);

      s.send(GamePageMessage.PressedPad({ action: "back" }))
        .expectExact(Router.Push)
        .resolve(Router.Push, "navigated");
      s.send(GamePageMessage.PressedPad({ action: "down" }))
        .expectExact(MoveFocus.make({ direction: "down" }))
        .resolve(MoveFocus, undefined);
    }),
  );
});
